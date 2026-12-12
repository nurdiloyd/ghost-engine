#include "Contexts/Editor/UI/Scenes/ApiKeyScene/EditorUIApiKeyScene.h"
#include <filesystem>
#include <fstream>
#include <thread>
#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/AI/AIService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/SaveFiles.h"

EditorUIApiKeyScene::EditorUIApiKeyScene(EditorUI& in_ui) : AEditorUIScene(in_ui)
{
    WindowService* windowService = Contexts::Get<WindowService>();
    window = windowService->GetNativeWindow();
    uiSvc = Contexts::Get<UIService>();
    LoadApiKey();
}

EditorUIApiKeyScene::~EditorUIApiKeyScene()
{
    if (validationThread.joinable())
    {
        validationThread.join();
    }
}

void EditorUIApiKeyScene::LoadApiKey()
{
    std::ifstream keyFile(std::filesystem::path(Constants::AnthropicApiKeyFile()), std::ios::in);
    if (keyFile.is_open())
    {
        std::getline(keyFile, apiKeyBuffer);
        keyFile.close();
    }
}

void EditorUIApiKeyScene::SaveApiKey()
{
    // Whole, since another editor sharing this data folder may be reading it
    // (editor-tabs.md M1).
    std::string keyError;
    SaveFiles::WriteAtomically(Constants::AnthropicApiKeyFile(), apiKeyBuffer, 0, keyError);
}

void EditorUIApiKeyScene::StartValidation(const std::string& key)
{
    if (isCheckingKey.load())
    {
        return;
    }

    isCheckingKey.store(true);
    keyErrorMessage = "";
    std::string keyToCheck = key;
    // The previous check has finished (isCheckingKey was false); collect it.
    if (validationThread.joinable())
    {
        validationThread.join();
    }
    validationThread = std::thread([this, keyToCheck]()
    {
        AIService* aiService = Contexts::Get<AIService>();
        bool isValid = aiService->ValidateApiKey(keyToCheck, this->keyErrorMessage);
        this->isKeyValid.store(isValid);
        this->keyCheckFinished.store(true);
        this->isCheckingKey.store(false);
    });
}

void EditorUIApiKeyScene::DrawScene(int windowWidth, int windowHeight)
{
    BendGUI::DrawPanel(0, 0, windowWidth, windowHeight, Theme::Background);

    float panelWidth = 400.0f;
    float panelHeight = 300.0f;
    float panelX = (windowWidth - panelWidth) / 2.0f;
    float panelY = (windowHeight - panelHeight) / 2.0f;

    std::string title = "Welcome to Ghost Engine";
    float titleWidth = BendGUI::GetTextWidth(title, 0.8f);
    BendGUI::DrawText(title, panelX + (panelWidth - titleWidth) / 2.0f, panelY + 50.0f, 0.8f, Theme::TextLightGray);

    float inputWidth = 450.0f;
    float inputHeight = 40.0f;
    float inputX = panelX + (panelWidth - inputWidth) / 2.0f;
    float inputY = panelY + 110.0f;

    BendGUI::DrawInput(inputX, inputY, inputWidth, inputHeight, apiKeyBuffer,
                       Theme::Background, Theme::TextLightGray, Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border,
                       "Anthropic API Key...", 0.6f);

    float buttonWidth = 200.0f;
    float buttonHeight = Theme::HeightButtonBig;
    float buttonX = panelX + (panelWidth - buttonWidth) / 2.0f;
    float buttonY = panelY + 180.0f;

    bool enterClicked = BendGUI::DrawButtonWithText(buttonX, buttonY, buttonWidth, buttonHeight, "Enter", Theme::Button,
                                                    Theme::ButtonHover, Theme::TextLightGray, 0.6f, Theme::RadiusButton,
                                                    Theme::StrokeRegular, Theme::Border);

    // A saved key is tried once without a click, so a returning user never
    // sees this screen for longer than the validation takes.
    if (!autoLoginAttempted)
    {
        autoLoginAttempted = true;
        if (!apiKeyBuffer.empty())
        {
            StartValidation(apiKeyBuffer);
        }
    }

    if (enterClicked && !isCheckingKey.load())
    {
        StartValidation(apiKeyBuffer);
    }

    if (keyCheckFinished.load())
    {
        keyCheckFinished.store(false);
        if (isKeyValid.load())
        {
            SaveApiKey();
            ui.SetScene(EditorScene::Home);
            return;
        }
    }

    if (!keyErrorMessage.empty())
    {
        float errorWidth = BendGUI::GetTextWidth(keyErrorMessage, 0.45f);
        BendGUI::DrawText(keyErrorMessage, panelX + (panelWidth - errorWidth) / 2.0f, buttonY + 70.0f, 0.45f, Theme::AppSign);
    }

    if (isCheckingKey.load())
    {
        float statusWidth = BendGUI::GetTextWidth("Validating...", 0.45f);
        BendGUI::DrawText("Validating...", panelX + (panelWidth - statusWidth) / 2.0f, buttonY + 70.0f, 0.45f, Theme::AppSign);
    }
}
