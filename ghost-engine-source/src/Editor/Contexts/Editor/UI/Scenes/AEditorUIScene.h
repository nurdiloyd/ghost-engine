#pragma once

class EditorUI;
class UIService;

class AEditorUIScene {
public:
    AEditorUIScene(EditorUI& in_ui) : ui(in_ui), window(nullptr), uiSvc(nullptr) {}
    virtual ~AEditorUIScene() = default;

    virtual void DrawScene(int win_w, int win_h) = 0;
    virtual bool CanDragWindow(int win_w) { return true; }
    // Whether a press at the pointer is one the window is dragged by: the
    // strip along the window's top, `stripHeight` tall, unless the scene
    // draws a bar of its own there to be held instead.
    virtual bool IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight)
    {
        return pointerY >= 0.0 && pointerY <= stripHeight;
    }
    // True while the scene shows a popup that owns the pointer and the keys.
    // EditorUI then hands the viewport and a running game nothing, the way a
    // focused text field keeps the keys to itself.
    virtual bool IsModalOpen() const { return false; }

protected:
    EditorUI& ui;
    void* window;
    UIService* uiSvc;
};
