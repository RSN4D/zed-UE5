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
#include "Widgets/Layout/SBox.h"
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
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2)
				[
					SNew(SButton)
					.OnClicked_Lambda([Subsystem]() -> FReply
					{
						if (!Subsystem)
						{
							return FReply::Handled();
						}

						if (Subsystem->IsPreviewActive())
						{
							Subsystem->StopPreview();
						}
						else
						{
							Subsystem->StartPreview();
						}

						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([Subsystem]() -> FText
						{
							if (Subsystem && Subsystem->IsPreviewActive())
							{
								return LOCTEXT("StopPreview", "Stop Preview");
							}
							return LOCTEXT("StartPreview", "Start Preview");
						})
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8, 0, 0, 0)
				[
					SNew(STextBlock)
					.Text_Lambda([Subsystem]() -> FText
					{
						if (!Subsystem)
						{
							return LOCTEXT("NoSubsystem", "Subsystem not available");
						}
						if (Subsystem->IsPreviewActive())
						{
							if (Subsystem->PreviewTexture)
							{
								return FText::Format(
									LOCTEXT("Streaming", "Streaming ({0}x{1})"),
									FText::AsNumber(Subsystem->PreviewTexture->GetSizeX()),
									FText::AsNumber(Subsystem->PreviewTexture->GetSizeY())
								);
							}
							return LOCTEXT("Opening", "Opening camera...");
						}
						return LOCTEXT("Stopped", "Stopped");
					})
				]
			]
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

	// Register a timer on the tab to update the brush when the texture changes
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
	// Property editor customizations
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomClassLayout(AZEDInitializer::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FZEDInitializerDetails::MakeInstance));
	PropertyModule.RegisterCustomClassLayout(AZEDCamera::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FZEDCameraDetails::MakeInstance));

	// Register the ZED Preview tab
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
