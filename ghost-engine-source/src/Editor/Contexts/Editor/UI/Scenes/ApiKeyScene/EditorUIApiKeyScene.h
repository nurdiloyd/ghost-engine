#pragma once
#include <string>
#include <atomic>
#include <thread>

#include "Contexts/Editor/UI/Scenes/AEditorUIScene.h"

class EditorUI;
class UIService;

// The API key gate the app opens on. It asks for an Anthropic key (or reuses
// the saved one), validates it against the API on a worker thread, and hands
// over to the Home scene once a key is accepted. Nothing leads back here from
// the editor; a key is changed later with the /apikey chat command.
class EditorUIApiKeyScene : public AEditorUIScene
{
public:
    EditorUIApiKeyScene(EditorUI& in_ui);
    // Waits for a key check still on its way: the thread writes into this scene.
    ~EditorUIApiKeyScene() override;
    void DrawScene(int windowWidth, int windowHeight) override;

private:
    void LoadApiKey();
    void SaveApiKey();
    void StartValidation(const std::string& key);

    std::string apiKeyBuffer;
    std::string keyErrorMessage = "";
    std::atomic<bool> isCheckingKey{false};
    std::atomic<bool> keyCheckFinished{false};
    std::atomic<bool> isKeyValid{false};
    bool autoLoginAttempted{false};
    // The key check, joined rather than detached (CLAUDE.md, threading).
    std::thread validationThread;
};
