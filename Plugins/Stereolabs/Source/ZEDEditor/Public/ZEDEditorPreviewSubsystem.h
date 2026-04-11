//======= Copyright (c) Stereolabs Corporation, All rights reserved. ===============

#pragma once

#include "EditorSubsystem.h"
#include "Engine/Texture2D.h"
#include "Containers/Ticker.h"
#include "RHITypes.h"
#include "Stereolabs/Public/Core/StereolabsBaseTypes.h"

#include "ZEDEditorPreviewSubsystem.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogZEDEditorPreview, Log, All);

/**
 * Editor subsystem that opens the ZED camera and streams frames
 * into a UTexture2D for display in a Slate tab — no Play required.
 * Loads parameters from the same INI files as BP_ZED_Initializer.
 * Supports body tracking with head bounding box and transform overlays.
 */
UCLASS()
class ZEDEDITOR_API UZEDEditorPreviewSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void StartPreview();

	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void StopPreview();

	UFUNCTION(BlueprintPure, Category = "ZED|Editor")
	bool IsPreviewActive() const { return bIsPreviewActive; }

	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void EnableBodyTracking();

	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void DisableBodyTracking();

	bool IsBodyTrackingActive() const { return bBodyTrackingActive; }

	/** The texture containing the latest camera frame (with overlays). */
	UPROPERTY()
	TObjectPtr<UTexture2D> PreviewTexture;

	// Body tracking UI state (public so Slate lambdas can access)
	bool bBodyTrackingRequested = false;
	bool bBodyTrackingActive = false;
	bool bShowHeadBBox = true;
	bool bShowHeadTransform = true;
	bool bShowTrackingId = true;

	FSlBodies LatestBodies;
	FString BodyTrackingStatusText;

private:
	UFUNCTION()
	void OnCameraOpened();

	UFUNCTION()
	void OnTrackingEnabled(bool bSuccess, ESlErrorCode ErrorCode, const FVector& Location, const FRotator& Rotation);

	UFUNCTION()
	void OnBodyTrackingEnabled(bool bSuccess, ESlErrorCode ErrorCode);

	bool Tick(float DeltaTime);

	void CreatePreviewTexture(int32 Width, int32 Height);
	void DestroyPreviewTexture();

	// Body retrieval and drawing
	void RetrieveAndDrawBodies(uint8* PixelData, int32 Width, int32 Height);
	void DrawHeadBBox2D(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body);
	void DrawHeadBBox3D(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body);
	void DrawHeadAxes(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body);
	void DrawTrackingId(uint8* Pixels, int32 W, int32 H, const FSlBodyData& Body);
	FVector2D ProjectToImage(const FVector& Point3D) const;
	static void DrawLine(uint8* Pixels, int32 W, int32 H, FVector2D A, FVector2D B, FColor Color, int32 Thickness = 2);
	static void DrawDigit(uint8* Pixels, int32 W, int32 H, int32 X, int32 Y, int32 Digit, FColor Color, int32 Scale = 2);

	bool bIsPreviewActive = false;
	bool bTrackingEnabled = false;
	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle PIEBeginHandle;
	FDelegateHandle PIEEndHandle;

	void* CpuImageMat = nullptr;

	int32 FrameWidth = 0;
	int32 FrameHeight = 0;

	FUpdateTextureRegion2D TextureRegion;

	// Parameters loaded from INI (same as BP_ZED_Initializer)
	FSlInitParameters InitParams;
	FSlPositionalTrackingParameters TrackingParams;
	FSlRuntimeParameters RuntimeParams;
	FSlBodyTrackingParameters BodyTrackingParams;
	FSlBodyTrackingRuntimeParameters BodyTrackingRuntimeParams;

	// Camera intrinsics for 3D->2D projection
	float Fx = 0.f;
	float Fy = 0.f;
	float Cx = 0.f;
	float Cy = 0.f;
};
