#include "ZEDEditorPlugin.h"
#include "ZEDEditorPrivatePCH.h"
#include "ZEDEditor/Public/ZEDInitializerDetails.h"
#include "ZEDEditor/Public/ZEDCameraDetails.h"
#include "ZEDEditor/Public/ZEDEditorPreviewSubsystem.h"
#include "ZED/Public/Core/ZEDInitializer.h"
#include "ZED/Public/Core/ZEDCamera.h"

#include "Framework/Docking/TabManager.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/SlateTypes.h"
#include "Engine/Texture2D.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "FStereolabsZEDEditor"

static const FName ZEDPreviewTabName(TEXT("ZEDPreview"));

static TSharedRef<SDockTab> SpawnZEDPreviewTab(const FSpawnTabArgs& Args)
{
	UZEDEditorPreviewSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UZEDEditorPreviewSubsystem>() : nullptr;

	// Shared brush that references the subsystem's texture
	TSharedPtr<FSlateBrush> Brush = MakeShareable(new FSlateBrush());
	Brush->DrawAs = ESlateBrushDrawType::Image;
	Brush->Tiling = ESlateBrushTileType::NoTile;
	Brush->ImageSize = FVector2D(1280, 720);

	auto UpdateBrush = [Brush, Subsystem]()
	{
		if (Subsystem && Subsystem->PreviewTexture)
		{
			Brush->SetResourceObject(Subsystem->PreviewTexture);
			Brush->ImageSize = FVector2D(
				Subsystem->PreviewTexture->GetSizeX(),
				Subsystem->PreviewTexture->GetSizeY()
			);
		}
		else
		{
			Brush->SetResourceObject(nullptr);
		}
	};

	TSharedRef<SDockTab> Tab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label(LOCTEXT("ZEDPreviewTabTitle", "ZED Preview"))
		[
			SNew(SVerticalBox)

			// ── Row 1: Camera controls ──
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4)
			[
				SNew(SHorizontalBox)
				// Start/Stop Preview
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2)
				[
					SNew(SButton)
					.OnClicked_Lambda([Subsystem]() -> FReply
					{
						if (!Subsystem) return FReply::Handled();
						if (Subsystem->IsPreviewActive())
							Subsystem->StopPreview();
						else
							Subsystem->StartPreview();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([Subsystem]() -> FText
						{
							if (Subsystem && Subsystem->IsPreviewActive())
								return LOCTEXT("StopPreview", "Stop Preview");
							return LOCTEXT("StartPreview", "Start Preview");
						})
					]
				]
				// Camera status
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8, 0, 0, 0)
				[
					SNew(STextBlock)
					.Text_Lambda([Subsystem]() -> FText
					{
						if (!Subsystem) return LOCTEXT("NoSubsystem", "N/A");
						if (Subsystem->IsPreviewActive())
						{
							if (Subsystem->PreviewTexture)
								return FText::Format(LOCTEXT("Streaming", "Streaming ({0}x{1})"),
									FText::AsNumber(Subsystem->PreviewTexture->GetSizeX()),
									FText::AsNumber(Subsystem->PreviewTexture->GetSizeY()));
							return LOCTEXT("Opening", "Opening camera...");
						}
						return LOCTEXT("Stopped", "Stopped");
					})
				]
				// Separator
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8, 0)
				[
					SNew(SSeparator)
					.Orientation(Orient_Vertical)
				]
				// Body Tracking toggle
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2)
				[
					SNew(SButton)
					.IsEnabled_Lambda([Subsystem]()
					{
						return Subsystem && Subsystem->IsPreviewActive();
					})
					.OnClicked_Lambda([Subsystem]() -> FReply
					{
						if (!Subsystem) return FReply::Handled();
						if (Subsystem->IsBodyTrackingActive() || Subsystem->bBodyTrackingRequested)
							Subsystem->DisableBodyTracking();
						else
							Subsystem->EnableBodyTracking();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([Subsystem]() -> FText
						{
							if (!Subsystem) return LOCTEXT("EnableBT", "Body Tracking");
							if (Subsystem->IsBodyTrackingActive())
								return LOCTEXT("DisableBT", "Disable Body Tracking");
							if (Subsystem->bBodyTrackingRequested)
								return LOCTEXT("EnablingBT", "Enabling...");
							return LOCTEXT("EnableBT", "Enable Body Tracking");
						})
					]
				]
				// Head BBox checkbox
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8, 0, 0, 0)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([Subsystem]()
					{
						return (Subsystem && Subsystem->bShowHeadBBox) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([Subsystem](ECheckBoxState State)
					{
						if (Subsystem) Subsystem->bShowHeadBBox = (State == ECheckBoxState::Checked);
					})
					[
						SNew(STextBlock).Text(LOCTEXT("ShowBBox", "Head BBox"))
					]
				]
				// Head Transform checkbox
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8, 0, 0, 0)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([Subsystem]()
					{
						return (Subsystem && Subsystem->bShowHeadTransform) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([Subsystem](ECheckBoxState State)
					{
						if (Subsystem) Subsystem->bShowHeadTransform = (State == ECheckBoxState::Checked);
					})
					[
						SNew(STextBlock).Text(LOCTEXT("ShowTransform", "Head Transform"))
					]
				]
				// Tracking ID checkbox
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8, 0, 0, 0)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([Subsystem]()
					{
						return (Subsystem && Subsystem->bShowTrackingId) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([Subsystem](ECheckBoxState State)
					{
						if (Subsystem) Subsystem->bShowTrackingId = (State == ECheckBoxState::Checked);
					})
					[
						SNew(STextBlock).Text(LOCTEXT("ShowTrackingId", "Tracking ID"))
					]
				]
			]

			// ── Row 2: Body tracking status / head transform readout ──
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4, 0)
			[
				SNew(STextBlock)
				.Text_Lambda([Subsystem]() -> FText
				{
					if (!Subsystem) return FText::GetEmpty();

					// Show status text during enable/error
					if (!Subsystem->BodyTrackingStatusText.IsEmpty())
						return FText::FromString(Subsystem->BodyTrackingStatusText);

					if (!Subsystem->IsBodyTrackingActive())
						return FText::GetEmpty();

					if (Subsystem->LatestBodies.BodyList.Num() == 0)
						return LOCTEXT("NoBodies", "No bodies detected");

					const FSlBodyData& Body = Subsystem->LatestBodies.BodyList[0];
					FVector Pos = Body.HeadPosition;
					FRotator Rot = Body.GlobalRootOrientation.Rotator();
					return FText::Format(
						LOCTEXT("HeadTransformFmt",
							"ID:{0}  |  Head Pos: ({1}, {2}, {3}) cm  |  Rot: (P:{4}, Y:{5}, R:{6})"),
						FText::AsNumber(Body.Id),
						FText::AsNumber(FMath::RoundToInt(Pos.X)),
						FText::AsNumber(FMath::RoundToInt(Pos.Y)),
						FText::AsNumber(FMath::RoundToInt(Pos.Z)),
						FText::AsNumber(FMath::RoundToInt(Rot.Pitch)),
						FText::AsNumber(FMath::RoundToInt(Rot.Yaw)),
						FText::AsNumber(FMath::RoundToInt(Rot.Roll))
					);
				})
			]

			// ── Row 3: Camera image ──
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			.Padding(4)
			[
				SNew(SBox)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(Brush.Get())
				]
			]
		];

	// Timer to update brush resource
	Tab->RegisterActiveTimer(0.1f,
		FWidgetActiveTimerDelegate::CreateLambda([UpdateBrush](double, float) -> EActiveTimerReturnType
		{
			UpdateBrush();
			return EActiveTimerReturnType::Continue;
		})
	);

	// Auto-stop preview when tab is closed
	Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([Subsystem](TSharedRef<SDockTab>)
	{
		if (Subsystem && Subsystem->IsPreviewActive())
		{
			Subsystem->StopPreview();
		}
	}));

	return Tab;
}

void FStereolabsZEDEditor::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomClassLayout(AZEDInitializer::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FZEDInitializerDetails::MakeInstance));
	PropertyModule.RegisterCustomClassLayout(AZEDCamera::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FZEDCameraDetails::MakeInstance));

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		ZEDPreviewTabName,
		FOnSpawnTab::CreateStatic(&SpawnZEDPreviewTab))
		.SetDisplayName(LOCTEXT("ZEDPreviewTabTitle", "ZED Preview"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
}

void FStereolabsZEDEditor::ShutdownModule()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(ZEDPreviewTabName);

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.UnregisterCustomClassLayout(AZEDCamera::StaticClass()->GetFName());
	PropertyModule.UnregisterCustomClassLayout(AZEDInitializer::StaticClass()->GetFName());
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FStereolabsZEDEditor, ZEDEditor)
