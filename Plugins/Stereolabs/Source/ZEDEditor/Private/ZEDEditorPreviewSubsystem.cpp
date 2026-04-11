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

void UZEDEditorPreviewSubsystem::StartPreview()
{
	if (bIsPreviewActive)
	{
		UE_LOG(LogZEDEditorPreview, Warning, TEXT("Preview already active."));
		return;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Starting ZED editor preview..."));

	// Create the proxy singleton if it doesn't exist
	CreateSlCameraProxyInstance();

	if (!GSlCameraProxy)
	{
		UE_LOG(LogZEDEditorPreview, Error, TEXT("Failed to create camera proxy."));
		return;
	}

	// Listen for camera opened (dynamic multicast delegate)
	GSlCameraProxy->OnCameraOpened.AddDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);

	// Set up default init parameters — 720p, no depth (faster), USB input
	FSlInitParameters InitParams;
	InitParams.Resolution = ESlResolution::R_HD720;
	InitParams.FPS = 30;
	InitParams.DepthMode = ESlDepthMode::DM_None;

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

	// Mark inactive first so the tick callback exits early
	bIsPreviewActive = false;

	// Remove ticker to stop new ticks from firing
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	// Wait for any in-flight render thread tasks to complete before freeing resources
	FlushRenderingCommands();

	// Now safe to free sl_mat (no render thread tasks reference it)
	if (CpuImageMat)
	{
		sl_mat_free(CpuImageMat, SL_MEM_CPU);
		CpuImageMat = nullptr;
	}

	// Close camera and free proxy
	if (GSlCameraProxy)
	{
		GSlCameraProxy->OnCameraOpened.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);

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

	// Remove delegate — we only need it once
	GSlCameraProxy->OnCameraOpened.RemoveDynamic(this, &UZEDEditorPreviewSubsystem::OnCameraOpened);

	// Get camera resolution
	FSlCameraInformation CamInfo = GSlCameraProxy->GetCameraInformation(FIntPoint(0, 0));
	FrameWidth = CamInfo.Resolution.X;
	FrameHeight = CamInfo.Resolution.Y;

	if (FrameWidth <= 0 || FrameHeight <= 0)
	{
		// Fallback to 1280x720
		FrameWidth = 1280;
		FrameHeight = 720;
	}

	UE_LOG(LogZEDEditorPreview, Log, TEXT("Preview resolution: %dx%d"), FrameWidth, FrameHeight);

	// Create the CPU sl_mat for image retrieval (BGRA8)
	CpuImageMat = sl_mat_create_new(FrameWidth, FrameHeight, SL_MAT_TYPE_U8_C4, SL_MEM_CPU);

	// Create the UTexture2D
	CreatePreviewTexture(FrameWidth, FrameHeight);

	// Start the ticker to grab frames at ~30 Hz
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UZEDEditorPreviewSubsystem::Tick),
		1.0f / 30.0f
	);
}

bool UZEDEditorPreviewSubsystem::Tick(float DeltaTime)
{
	if (!bIsPreviewActive || !GSlCameraProxy || !GSlCameraProxy->IsCameraOpened())
	{
		return true; // keep ticker alive
	}

	if (!CpuImageMat || !PreviewTexture)
	{
		return true;
	}

	int CameraID = GSlCameraProxy->GetCameraID();

	// Grab a frame using default runtime parameters
	SL_RuntimeParameters* RtParams = sl_get_runtime_parameters(CameraID);
	int GrabResult = sl_grab(CameraID, RtParams);

	if (GrabResult != (int)SL_ERROR_CODE_SUCCESS)
	{
		return true; // skip this tick, try next
	}

	// Retrieve the left eye image to CPU memory
	int RetrieveResult = sl_retrieve_image(CameraID, CpuImageMat, SL_VIEW_LEFT, SL_MEM_CPU, FrameWidth, FrameHeight, 0);

	if (RetrieveResult != (int)SL_ERROR_CODE_SUCCESS)
	{
		return true;
	}

	// Get pointer to CPU pixel data
	int* PixelDataRaw = sl_mat_get_ptr(CpuImageMat, SL_MEM_CPU);
	uint8* PixelData = reinterpret_cast<uint8*>(PixelDataRaw);

	if (!PixelData)
	{
		return true;
	}

	// Copy to the UTexture2D on the render thread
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

	return true; // keep ticker alive
}

void UZEDEditorPreviewSubsystem::CreatePreviewTexture(int32 Width, int32 Height)
{
	PreviewTexture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, TEXT("ZEDEditorPreview"));
	PreviewTexture->Filter = TF_Bilinear;
	PreviewTexture->AddressX = TA_Clamp;
	PreviewTexture->AddressY = TA_Clamp;
	PreviewTexture->SRGB = true;
	PreviewTexture->AddToRoot(); // prevent GC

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
