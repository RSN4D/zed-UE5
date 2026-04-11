//======= Copyright (c) Stereolabs Corporation, All rights reserved. ===============

#pragma once

#include "EditorSubsystem.h"
#include "Engine/Texture2D.h"
#include "Containers/Ticker.h"
#include "RHITypes.h"

#include "ZEDEditorPreviewSubsystem.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogZEDEditorPreview, Log, All);

/**
 * Editor subsystem that opens the ZED camera and streams frames
 * into a UTexture2D for display in a Slate tab — no Play required.
 */
UCLASS()
class ZEDEDITOR_API UZEDEditorPreviewSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Open the ZED camera and start grabbing frames. */
	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void StartPreview();

	/** Stop grabbing and close the ZED camera. */
	UFUNCTION(BlueprintCallable, Category = "ZED|Editor")
	void StopPreview();

	UFUNCTION(BlueprintPure, Category = "ZED|Editor")
	bool IsPreviewActive() const { return bIsPreviewActive; }

	/** The texture containing the latest camera frame. */
	UPROPERTY()
	TObjectPtr<UTexture2D> PreviewTexture;

private:
	/** Called by the proxy when the camera finishes opening. */
	UFUNCTION()
	void OnCameraOpened();

	/** Ticker callback — grabs a frame and pushes pixels to PreviewTexture. */
	bool Tick(float DeltaTime);

	void CreatePreviewTexture(int32 Width, int32 Height);
	void DestroyPreviewTexture();

	bool bIsPreviewActive = false;
	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle PIEBeginHandle;
	FDelegateHandle PIEEndHandle;

	/** sl_mat handle for CPU-side image retrieval. */
	void* CpuImageMat = nullptr;

	int32 FrameWidth = 0;
	int32 FrameHeight = 0;

	FUpdateTextureRegion2D TextureRegion;
};
