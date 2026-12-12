#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"

#include <atomic>
#include <mutex>
#include <condition_variable>
#include <vector>

class EditorUI;

class UIService : public IAppContextUnit {
public:
    double currentMouseX = 0.0;
    double currentMouseY = 0.0;

    // Wheel movement collected since the last frame, in notches. BendGUI keeps
    // its own copy for scroll views; this one exists so the Scene viewport can
    // zoom from the same events. EditorUI::Render clears it once per frame after
    // the scene has had its chance to read it.
    double frameScrollDelta = 0.0;
    
    void Bind() override;
    void Update() override;
    void Shutdown() override;
    void CreateEditorUI();
    EditorUI* GetEditorUI() const { return editorUI; }

private:
    EditorUI* editorUI = nullptr;
};
