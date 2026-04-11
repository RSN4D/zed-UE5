//======= Copyright (c) Stereolabs Corporation, All rights reserved. ===============

#include "ZEDEditorPreviewSubsystem.h"
#include "Stereolabs/Public/Core/StereolabsCameraProxy.h"
#include "Stereolabs/Public/Core/StereolabsCoreGlobals.h"
#include "Stereolabs/Public/Core/StereolabsBaseTypes.h"

#include "Editor.h"
#include "Async/Async.h"
#include "Engine/Texture2D.h"
#include "RenderingThread.h"

DEFINE_LOG_CATEGORY(LogZEDEditorPreview);

// Same path used by AZEDInitializer (ZEDInitializer.cpp)
#define ZED_EDITOR_CONFIG_PATH FPaths::Combine(*FPaths::ProjectDir(), *FString("Saved/Config/ZED/ZED.ini"))

// ─── Lifecycle ───────────────────────────────────────────────────────

void UZEDEditorPreviewSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PIEBeginHandle = FEditorDelegates::PreBeginPIE.AddLambda([this](bool bIsSimulating)
	{
		if (bIsPreviewActive)
		{
			UE_LOG(LogZEDEditorPreview, Log, TEXT("Stopping ZED preview before PIE starts."));
			StopPreview();
		}
	});
}

void UZEDEditorPreviewSubsystem::Deinitialize()
{
	StopPreview();

	FEditorDelegates::PreBeginPIE.Remove(PIEBeginHandle);

	if (PIEEndHandle.IsValid())
	{
		FEditorDelegates::EndPIE.Remove(PIEEndHandle);
	}

	Super::Deinitialize();
}

// ─── Camera Preview ──────────────────────────────────────────────────

void UZEDEditorPreviewSubsystem::StartPreview()
{
	if (bIsPreviewActive)
	{
		UE_LOG(LogZEDEditorPreview, Warning, TEXT("Preview already active."));
		return;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Starting ZED editor preview..."));

	CreateSlCameraProxyInstance();

	if (!GSlCameraProxy)
	{
		UE_LOG(LogZEDEditorPreview, Error, TEXT("Failed to create camera proxy."));
		return;
	}

	// Load parameters from the same INI that BP_ZED_Initializer uses
	FString ConfigPath = ZED_EDITOR_CONFIG_PATH;
	if (FPaths::FileExists(ConfigPath))
	{
		UE_LOG(LogZEDEditorPreview, Log, TEXT("Loading parameters from: %s"), *ConfigPath);
		InitParams.Load(ConfigPath);
		TrackingParams.Load(ConfigPath);
		RuntimeParams.Load(ConfigPath);
	}
	else
	{
		UE_LOG(LogZEDEditorPreview, Warning, TEXT("Config file not found at %s, using defaults."), *ConfigPath);
	}

	// Override resolution for editor preview (keep it lightweight)
	InitParams.Resolution = ESlResolution::R_HD720;
	InitParams.FPS = 30;

	// Ensure depth is enabled (needed for body tracking)
	if (InitParams.DepthMode == ESlDepthMode::DM_None)
	{
		InitParams.DepthMode = ESlDepthMode::DM_Performance;
	}

	GSlCameraProxy->OnCameraOpened.AddDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);

	GSlCameraProxy->OpenCamera(InitParams);

	bIsPreviewActive = true;
}

void UZEDEditorPreviewSubsystem::StopPreview()
{
	if (!bIsPreviewActive)
	{
		return;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Stopping ZED editor preview."));

	bIsPreviewActive = false;

	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	FlushRenderingCommands();

	if (GSlCameraProxy)
	{
		if (bBodyTrackingActive)
		{
			GSlCameraProxy->DisableBodyTracking();
		}

		if (bTrackingEnabled)
		{
			GSlCameraProxy->DisableTracking();
		}
	}

	bBodyTrackingActive = false;
	bBodyTrackingRequested = false;
	bTrackingEnabled = false;
	LatestBodies = FSlBodies();
	BodyTrackingStatusText.Empty();

	if (CpuImageMat)
	{
		sl_mat_free(CpuImageMat, SL_MEM_CPU);
		CpuImageMat = nullptr;
	}

	if (GSlCameraProxy)
	{
		GSlCameraProxy->OnCameraOpened.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);
		GSlCameraProxy->OnTrackingEnabled.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnTrackingEnabled);
		GSlCameraProxy->OnBodyTrackingEnabled.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnBodyTrackingEnabled);

		if (GSlCameraProxy->IsCameraOpened())
		{
			GSlCameraProxy->CloseCamera();
		}
	}

	FreeSlCameraProxyInstance();

	DestroyPreviewTexture();

	FrameWidth = 0;
	FrameHeight = 0;
}

void UZEDEditorPreviewSubsystem::OnCameraOpened()
{
	if (!GSlCameraProxy)
	{
		return;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("ZED camera opened for editor preview."));

	GSlCameraProxy->OnCameraOpened.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);

	FSlCameraInformation CamInfo = GSlCameraProxy->GetCameraInformation(FIntPoint(0, 0));
	FrameWidth = CamInfo.Resolution.X;
	FrameHeight = CamInfo.Resolution.Y;

	if (FrameWidth <= 0 || FrameHeight <= 0)
	{
		FrameWidth = 1280;
		FrameHeight = 720;
	}

	// Cache camera intrinsics for 3D->2D projection
	FSlCameraParameters LeftParams = CamInfo.CalibrationParameters.LeftCameraParameters;
	Fx = LeftParams.HFocal;
	Fy = LeftParams.VFocal;
	Cx = LeftParams.OpticalCenterX;
	Cy = LeftParams.OpticalCenterY;

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Preview resolution: %dx%d, Fx=%.1f Fy=%.1f Cx=%.1f Cy=%.1f"),
		FrameWidth, FrameHeight, Fx, Fy, Cx, Cy);

	// Set runtime parameters on the proxy
	GSlCameraProxy->SetRuntimeParameters(RuntimeParams);

	CpuImageMat = sl_mat_create_new(FrameWidth, FrameHeight, SL_MAT_TYPE_U8_C4, SL_MEM_CPU);

	CreatePreviewTexture(FrameWidth, FrameHeight);

	// Enable positional tracking (required for body tracking later)
	if (TrackingParams.bEnableTracking)
	{
		UE_LOG(LogZEDEditorPreview, Log, TEXT("Enabling positional tracking..."));
		GSlCameraProxy->OnTrackingEnabled.AddDynamic(this, &UZEDEditorPreviewSubsystem::OnTrackingEnabled);
		GSlCameraProxy->EnableTracking(TrackingParams);
	}

	// Start the ticker to grab frames at ~30 Hz
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UZEDEditorPreviewSubsystem::Tick),
		1.0f / 30.0f
	);
}

void UZEDEditorPreviewSubsystem::OnTrackingEnabled(bool bSuccess, ESlErrorCode ErrorCode,
	const FVector& Location, const FRotator& Rotation)
{
	if (GSlCameraProxy)
	{
		GSlCameraProxy->OnTrackingEnabled.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnTrackingEnabled);
	}

	if (bSuccess)
	{
		bTrackingEnabled = true;
		UE_LOG(LogZEDEditorPreview, Log, TEXT("Positional tracking enabled."));
	}
	else
	{
		UE_LOG(LogZEDEditorPreview, Error, TEXT("Positional tracking failed: %s"), *EnumToString(ErrorCode));
	}
}

// ─── Body Tracking ───────────────────────────────────────────────────

void UZEDEditorPreviewSubsystem::EnableBodyTracking()
{
	if (!bIsPreviewActive || !GSlCameraProxy || !GSlCameraProxy->IsCameraOpened())
	{
		UE_LOG(LogZEDEditorPreview, Warning, TEXT("Cannot enable body tracking: camera not ready."));
		return;
	}

	if (!bTrackingEnabled)
	{
		BodyTrackingStatusText = TEXT("Positional tracking not enabled. Cannot start body tracking.");
		UE_LOG(LogZEDEditorPreview, Error, TEXT("%s"), *BodyTrackingStatusText);
		return;
	}

	if (bBodyTrackingActive || bBodyTrackingRequested)
	{
		return;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Enabling body tracking..."));
	bBodyTrackingRequested = true;
	BodyTrackingStatusText = TEXT("Enabling body tracking (may take a while on first run)...");

	GSlCameraProxy->OnBodyTrackingEnabled.AddDynamic(this, &UZEDEditorPreviewSubsystem::OnBodyTrackingEnabled);

	// Use default body tracking params (BF_BODY_38, BTM_HumanBodyMedium, fitting on)
	GSlCameraProxy->EnableBodyTracking(BodyTrackingParams);
}

void UZEDEditorPreviewSubsystem::DisableBodyTracking()
{
	if (GSlCameraProxy)
	{
		GSlCameraProxy->OnBodyTrackingEnabled.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnBodyTrackingEnabled);

		if (bBodyTrackingActive)
		{
			GSlCameraProxy->DisableBodyTracking();
		}
	}

	bBodyTrackingActive = false;
	bBodyTrackingRequested = false;
	LatestBodies = FSlBodies();
	BodyTrackingStatusText.Empty();
}

void UZEDEditorPreviewSubsystem::OnBodyTrackingEnabled(bool bSuccess, ESlErrorCode ErrorCode)
{
	if (GSlCameraProxy)
	{
		GSlCameraProxy->OnBodyTrackingEnabled.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnBodyTrackingEnabled);
	}

	if (bSuccess)
	{
		bBodyTrackingActive = true;
		BodyTrackingStatusText.Empty();
		UE_LOG(LogZEDEditorPreview, Log, TEXT("Body tracking enabled successfully."));
	}
	else
	{
		bBodyTrackingRequested = false;
		BodyTrackingStatusText = FString::Printf(TEXT("Body tracking failed: %s"), *EnumToString(ErrorCode));
		UE_LOG(LogZEDEditorPreview, Error, TEXT("%s"), *BodyTrackingStatusText);
	}
}

// ─── Frame Grab & Draw ──────────────────────────────────────────────

bool UZEDEditorPreviewSubsystem::Tick(float DeltaTime)
{
	if (!bIsPreviewActive || !GSlCameraProxy || !GSlCameraProxy->IsCameraOpened())
	{
		return true;
	}

	if (!CpuImageMat || !PreviewTexture)
	{
		return true;
	}

	int CameraID = GSlCameraProxy->GetCameraID();

	SL_RuntimeParameters* RtParams = sl_get_runtime_parameters(CameraID);
	int GrabResult = sl_grab(CameraID, RtParams);

	if (GrabResult != (int)SL_ERROR_CODE_SUCCESS)
	{
		return true;
	}

	int RetrieveResult = sl_retrieve_image(CameraID, CpuImageMat, SL_VIEW_LEFT, SL_MEM_CPU, FrameWidth, FrameHeight, 0);

	if (RetrieveResult != (int)SL_ERROR_CODE_SUCCESS)
	{
		return true;
	}

	uint8* PixelData = reinterpret_cast<uint8*>(sl_mat_get_ptr(CpuImageMat, SL_MEM_CPU));

	if (!PixelData)
	{
		return true;
	}

	// Retrieve bodies and draw overlays on the pixel buffer before upload
	if (bBodyTrackingActive)
	{
		RetrieveAndDrawBodies(PixelData, FrameWidth, FrameHeight);
	}

	int32 StepBytes = sl_mat_get_step_bytes(CpuImageMat, SL_MEM_CPU);
	int32 PixelBytes = sl_mat_get_pixel_bytes(CpuImageMat);
	FUpdateTextureRegion2D* RegionPtr = &TextureRegion;

	AsyncTask(ENamedThreads::ActualRenderingThread, [this, PixelData, StepBytes, PixelBytes, RegionPtr]()
	{
		if (PreviewTexture)
		{
			PreviewTexture->UpdateTextureRegions(0, 1, RegionPtr, StepBytes, PixelBytes, PixelData);
		}
	});

	return true;
}

void UZEDEditorPreviewSubsystem::RetrieveAndDrawBodies(uint8* PixelData, int32 Width, int32 Height)
{
	int CameraID = GSlCameraProxy->GetCameraID();

	SL_Bodies sl_bodies;
	SL_BodyTrackingRuntimeParameters bt_rt_params = sl::unreal::ToSlType(BodyTrackingRuntimeParams);

	int Err = sl_retrieve_bodies(CameraID, &bt_rt_params, &sl_bodies, 0);
	if (Err != (int)SL_ERROR_CODE_SUCCESS)
	{
		return;
	}

	LatestBodies = sl::unreal::ToUnrealType(sl_bodies, BodyTrackingParams.BodyFormat);

	for (const FSlBodyData& Body : LatestBodies.BodyList)
	{
		if (Body.TrackingState != ESlObjectTrackingState::OTS_Ok)
		{
			continue;
		}

		if (bShowHeadBBox)
		{
			DrawHeadBBox2D(PixelData, Width, Height, Body);
			DrawHeadBBox3D(PixelData, Width, Height, Body);
		}
		if (bShowHeadTransform)
		{
			DrawHeadAxes(PixelData, Width, Height, Body);
		}
		if (bShowTrackingId)
		{
			DrawTrackingId(PixelData, Width, Height, Body);
		}
	}
}

// ─── Drawing Helpers ─────────────────────────────────────────────────

void UZEDEditorPreviewSubsystem::DrawLine(uint8* Pixels, int32 W, int32 H,
	FVector2D A, FVector2D B, FColor Color, int32 Thickness)
{
	int32 x0 = FMath::RoundToInt32(A.X);
	int32 y0 = FMath::RoundToInt32(A.Y);
	int32 x1 = FMath::RoundToInt32(B.X);
	int32 y1 = FMath::RoundToInt32(B.Y);

	int32 dx = FMath::Abs(x1 - x0);
	int32 dy = -FMath::Abs(y1 - y0);
	int32 sx = (x0 < x1) ? 1 : -1;
	int32 sy = (y0 < y1) ? 1 : -1;
	int32 err = dx + dy;
	int32 halfT = Thickness / 2;

	while (true)
	{
		for (int32 ty = -halfT; ty <= halfT; ++ty)
		{
			for (int32 tx = -halfT; tx <= halfT; ++tx)
			{
				int32 px = x0 + tx;
				int32 py = y0 + ty;
				if (px >= 0 && px < W && py >= 0 && py < H)
				{
					int32 Offset = (py * W + px) * 4;
					Pixels[Offset + 0] = Color.B;
					Pixels[Offset + 1] = Color.G;
					Pixels[Offset + 2] = Color.R;
					Pixels[Offset + 3] = Color.A;
				}
			}
		}

		if (x0 == x1 && y0 == y1) break;
		int32 e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

FVector2D UZEDEditorPreviewSubsystem::ProjectToImage(const FVector& P) const
{
	// Convert from Unreal coords (X=fwd, Y=right, Z=up) to camera coords (X=right, Y=down, Z=fwd)
	float CamX = P.Y;
	float CamY = -P.Z;
	float CamZ = P.X;

	if (FMath::IsNearlyZero(CamZ) || CamZ < 0.f)
	{
		return FVector2D(-1, -1);
	}

	float u = Fx * CamX / CamZ + Cx;
	float v = Fy * CamY / CamZ + Cy;
	return FVector2D(u, v);
}

void UZEDEditorPreviewSubsystem::DrawHeadBBox2D(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body)
{
	if (Body.HeadBoundingBox2D.Num() < 4) return;

	FColor Green(0, 255, 0, 255);
	for (int32 i = 0; i < 4; ++i)
	{
		DrawLine(Pixels, W, H, Body.HeadBoundingBox2D[i], Body.HeadBoundingBox2D[(i + 1) % 4], Green, 2);
	}
}

void UZEDEditorPreviewSubsystem::DrawHeadBBox3D(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body)
{
	if (Body.HeadBoundingBox.Num() < 8) return;

	FVector2D Pts[8];
	for (int32 i = 0; i < 8; ++i)
	{
		Pts[i] = ProjectToImage(Body.HeadBoundingBox[i]);
		if (Pts[i].X < 0) return;
	}

	FColor Cyan(0, 255, 255, 255);

	// Top face: 0-1-2-3
	for (int32 i = 0; i < 4; ++i)
		DrawLine(Pixels, W, H, Pts[i], Pts[(i + 1) % 4], Cyan, 1);
	// Bottom face: 4-5-6-7
	for (int32 i = 4; i < 8; ++i)
		DrawLine(Pixels, W, H, Pts[i], Pts[4 + (i - 4 + 1) % 4], Cyan, 1);
	// Vertical edges: 0-4, 1-5, 2-6, 3-7
	for (int32 i = 0; i < 4; ++i)
		DrawLine(Pixels, W, H, Pts[i], Pts[i + 4], Cyan, 1);
}

void UZEDEditorPreviewSubsystem::DrawHeadAxes(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body)
{
	FVector2D Center = ProjectToImage(Body.HeadPosition);
	if (Center.X < 0) return;

	float AxisLength = 10.0f; // 10 cm
	FQuat Ori = Body.GlobalRootOrientation;

	FVector XEnd = Body.HeadPosition + Ori.RotateVector(FVector(AxisLength, 0, 0));
	FVector YEnd = Body.HeadPosition + Ori.RotateVector(FVector(0, AxisLength, 0));
	FVector ZEnd = Body.HeadPosition + Ori.RotateVector(FVector(0, 0, AxisLength));

	FVector2D XPt = ProjectToImage(XEnd);
	FVector2D YPt = ProjectToImage(YEnd);
	FVector2D ZPt = ProjectToImage(ZEnd);

	if (XPt.X >= 0) DrawLine(Pixels, W, H, Center, XPt, FColor(255, 0, 0, 255), 2);
	if (YPt.X >= 0) DrawLine(Pixels, W, H, Center, YPt, FColor(0, 255, 0, 255), 2);
	if (ZPt.X >= 0) DrawLine(Pixels, W, H, Center, ZPt, FColor(0, 100, 255, 255), 2);
}

// 5x7 bitmap font for digits 0-9
static const uint8 GDigitFont[10][7] = {
	{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
	{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
	{0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, // 2
	{0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, // 3
	{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
	{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
	{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
	{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
	{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
	{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // 9
};

void UZEDEditorPreviewSubsystem::DrawDigit(uint8* Pixels, int32 W, int32 H,
	int32 X, int32 Y, int32 Digit, FColor Color, int32 Scale)
{
	if (Digit < 0 || Digit > 9) return;

	for (int32 row = 0; row < 7; ++row)
	{
		uint8 RowBits = GDigitFont[Digit][row];
		for (int32 col = 0; col < 5; ++col)
		{
			if (RowBits & (1 << (4 - col)))
			{
				for (int32 sy = 0; sy < Scale; ++sy)
				{
					for (int32 sx = 0; sx < Scale; ++sx)
					{
						int32 px = X + col * Scale + sx;
						int32 py = Y + row * Scale + sy;
						if (px >= 0 && px < W && py >= 0 && py < H)
						{
							int32 Offset = (py * W + px) * 4;
							Pixels[Offset + 0] = Color.B;
							Pixels[Offset + 1] = Color.G;
							Pixels[Offset + 2] = Color.R;
							Pixels[Offset + 3] = Color.A;
						}
					}
				}
			}
		}
	}
}

void UZEDEditorPreviewSubsystem::DrawTrackingId(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body)
{
	// Position the ID label above the head bbox or at the projected head position
	FVector2D Pos;
	if (Body.HeadBoundingBox2D.Num() >= 4)
	{
		// Top-left of 2D head bbox, offset upward
		Pos = Body.HeadBoundingBox2D[0];
		Pos.Y -= 20;
	}
	else
	{
		Pos = ProjectToImage(Body.HeadPosition);
		if (Pos.X < 0) return;
		Pos.Y -= 20;
	}

	FColor Yellow(255, 255, 0, 255);
	int32 Scale = 2;
	int32 CharWidth = 5 * Scale + Scale; // 5 pixel cols * scale + spacing

	// Convert ID to digits and draw each
	int32 Id = Body.Id;
	if (Id < 0) Id = 0;

	FString IdStr = FString::FromInt(Id);
	int32 DrawX = FMath::RoundToInt32(Pos.X);
	int32 DrawY = FMath::RoundToInt32(Pos.Y);

	for (int32 i = 0; i < IdStr.Len(); ++i)
	{
		int32 Digit = IdStr[i] - '0';
		DrawDigit(Pixels, W, H, DrawX + i * CharWidth, DrawY, Digit, Yellow, Scale);
	}
}

// ─── Texture Management ──────────────────────────────────────────────

void UZEDEditorPreviewSubsystem::CreatePreviewTexture(int32 Width, int32 Height)
{
	PreviewTexture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, TEXT("ZEDEditorPreview"));
	PreviewTexture->Filter = TF_Bilinear;
	PreviewTexture->AddressX = TA_Clamp;
	PreviewTexture->AddressY = TA_Clamp;
	PreviewTexture->SRGB = true;
	PreviewTexture->AddToRoot();

	PreviewTexture->UpdateResource();

	TextureRegion = FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height);
}

void UZEDEditorPreviewSubsystem::DestroyPreviewTexture()
{
	if (PreviewTexture)
	{
		PreviewTexture->RemoveFromRoot();
		PreviewTexture = nullptr;
	}
}
