#pragma once

#include "Contexts/Game/SceneViewColors.h"
#include "Infrastructure/Vector4.h"

#include <string>
#include <vector>

#if defined(__APPLE__) && defined(__OBJC__)
#import <Cocoa/Cocoa.h>
#endif

// The colours the editor draws with. Each is one value in the editor,
// defined in Theme.cpp, and read at every draw, so a colour changed from
// Home's settings popup (set_theme_color) is drawn so from the next frame.
// The runtime keeps no theme (game-ui.md M5): what it draws for the editor —
// the Scene view's overlay, the agent's glow and pointer — is handed its
// colours from here every frame (CurrentSceneViewColors, AgentOverlay).
// Each starts at one of two palettes, the dark one or the light one, by the
// appearance (SetAppearance). Some names are the dark palette's, so
// TextLightGray is the light one's near-black.
namespace Theme {

    // Backgrounds
    extern Vector4 Background;
    // What the viewport is cleared to behind the world: all of the Scene
    // view around the grid, and the Game view of a scene with no sky of its
    // own (GameHost::RenderActiveGame). The window around the Game view's
    // frame stays Background. A step darker than Background in either
    // palette, so the world sits a little below the editor around it.
    extern Vector4 SceneBackground;
    
    // Borders
    extern Vector4 Border;
    extern Vector4 BorderLight;

    // Buttons
    extern Vector4 Button;
    extern Vector4 ButtonHover;

    // Text
    extern Vector4 TextLightGray;
    extern Vector4 TextGray;
    // The engine's own colour, its accent: Play's pulsing border, the window's
    // glow while an AI is at work in it and the agent pointer's dot, a failed
    // build's line and the buttons that act on one.
    extern Vector4 AppSign;

    // The world's axes as the Scene view draws them: X and Z in the grid's
    // colours (EditorOverlay's grid shader), Y — which the grid has no line
    // for — in the gizmo's green (GizmoY below).
    extern Vector4 AxisX;
    extern Vector4 AxisY;
    extern Vector4 AxisZ;

    // The Scene view's grid lines (EditorOverlay's grid shader): the light one
    // for the finest level that shows, the heavier one for the level above it.
    extern Vector4 GridMinor;
    extern Vector4 GridMajor;

    // The move/rotate/scale gizmo's handles (GameHost), one per axis, and the
    // one being dragged, so the axis says it is the one answering.
    extern Vector4 GizmoX;
    extern Vector4 GizmoY;
    extern Vector4 GizmoZ;
    extern Vector4 GizmoHeld;

    // The Scene view's selection outline. Deliberately warm, because the accent
    // above is what a running game's border pulses in and a selected object is
    // not a running one.
    extern Vector4 Selection;

    // The Scene view's collider outlines: what the physics thinks is there.
    // Unlike the selection's orange and every gizmo axis, so an outline is
    // never mistaken for either.
    extern Vector4 ColliderOutline;

    // The Scene view's camera outlines: light for the camera the Game view is
    // drawn through, dim for one it is not; a selected one takes the
    // selection's orange.
    extern Vector4 CameraOutline;
    extern Vector4 CameraOutlineIdle;

    // The veil a popup or the command palette lays over the window behind it.
    extern Vector4 Dim;

    // The shadow under the agent's pointer while it holds the lock.
    extern Vector4 PointerShadow;

    // The shadow under a popup menu: Add Component's and a Hierarchy row's.
    extern Vector4 MenuShadow;

    // Selected text in a text field or the chat (BendGUI's own colour, handed
    // to it at boot with BendGUI::SetTextSelectionColor).
    extern Vector4 TextSelection;

    // The agent status dot in the window's bottom-left corner
    // (EditorUI::DrawAgentStatus): green while a Claude session is connected
    // through MCP or any agent is using the editor (AgentServer::ActiveAgent),
    // amber while the agent server listens with neither, red when it could
    // not listen at all. StatusDown is also the armed Remove button
    // in the Inspector: one more click and it acts.
    extern Vector4 StatusConnected;
    extern Vector4 StatusWaiting;
    extern Vector4 StatusDown;

    // The width every stroke the editor draws is: a panel's, a button's and a
    // field's edge, and a separator's line. In points, so one pixel on a
    // Retina display. The Scene view's outlines, gizmo and grid are
    // OpenGL lines one pixel wide, which a core profile cannot thicken, so
    // they are not among these.
    extern float StrokeRegular;

    // Every radius below is a BendGUI Smooth corner (BendGUI::Corner, set
    // as the default in EditorUI::Bind at CornerSmoothing): a circular arc of
    // the radius eased into the edges, whose curve leaves an edge about
    // radius * (1 + 0.8 * CornerSmoothing) from the corner. A radius of at
    // least half a shape's height would draw a pill, with plain semicircle
    // ends; the radii start below half the heights they round, so a button
    // and a field are rounded rects.
    //
    // The corner radius every button the editor draws is rounded by, in
    // points: the top bar's, a popup's, a command palette row, the small
    // delete and Remove ones. The big
    // ones are Home's list: New Project, a project's row and the open-by-path
    // row. The Inspector's component cards and the Add Component and
    // Hierarchy menus are rounded by RadiusButton too, the boxes in them and
    // the Hierarchy's rows by RadiusButtonSmall, and a button nobody sees (a
    // popup's dim, a component's header) has none.
    extern float RadiusButton;
    extern float RadiusButtonBig;

    // The corner radius every text field the editor draws is rounded by, in
    // points: a settings field and the Default and Theme toggle beside it,
    // the sky colour and its Default, an object's or the project's name typed
    // in place, the command palette's filter, the API key, the chat prompt
    // and Home's open-by-path; and every box in the side panel, none of
    // which follows the card it is in: a Hierarchy row, Add Component, the
    // fields, switches, choices, gizmo modes and Remove on a component card,
    // and the Add Component and Hierarchy menus' items.
    extern float RadiusButtonSmall;

    // The corner radius of the editor's panels: the viewport's frame, the
    // side panel's Hierarchy and Inspector cards, and every popup (Home's
    // settings, Adjust, the build popup and the command palette), and the
    // top bar's card.
    extern float RadiusPanel;

    // How much of each corner's quarter turn the Smooth corner's ramps take,
    // 0 to 1 (BendGUI::Corner::smoothing): 0 is a plain round corner, and
    // the higher it is, the longer and softer the corner's run into the
    // edges. Every corner the editor draws by a radius takes it, handed to
    // BendGUI each frame (EditorUI::Render) as Home's settings popup may
    // change it; a pill has no room for the ramps and is the same at any.
    extern float CornerSmoothing;

    // How wide every popup is, whatever it holds, in points: the window is
    // never narrower than 800, so it always fits. One as tall as the window
    // stays PopupMargin from the bar above it and from the window's bottom,
    // as far as its own content stays from its sides.
    constexpr float PopupWidth = 540.0f;
    constexpr float PopupMargin = 24.0f;

    // How long a workspace takes to grow out of its node on the project's
    // map, and to go back into it, in seconds (project-flow.md M2 c).
    constexpr float WorkspaceOpeningSeconds = 0.2f;
    // The curve it follows, from 0 to 1 as the time goes from 0 to 1: an ease
    // out, the cubic 1 - (1 - t)^3, quick at first and settling at the end.
    inline float WorkspaceOpeningEase(float t)
    {
        float clamped = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        float rest = 1.0f - clamped;
        return 1.0f - rest * rest * rest;
    }

    // How far apart the editor's cards stand, in points: the top bar's and
    // the Hierarchy, the top bar's and the Game view's frame, the Hierarchy
    // and the Inspector, and one component card in the Inspector and the next.
    extern float PanelGap;
    // How much further than Theme::PanelGap the editor's cards stand in
    // from the window's edges, in points: each stands WindowPadding()
    // from them, the top bar's from its top and sides, the side panel's
    // Hierarchy and Inspector from the column's sides and the window's
    // bottom, the Game view's frame from its column's sides (and from its
    // bottom where no status dot is drawn under it).
    extern float WindowInset;
    // How far the editor's cards stand in from the window's edges, in
    // points: PanelGap and WindowInset beyond it. A function, so it follows
    // either when Home's settings popup changes it.
    inline float WindowPadding()
    {
        return PanelGap + WindowInset;
    }
    // How far what a card holds sits from the card's edges, in points:
    // `gaps` PanelGaps and a stroke beyond them, so it clears the card's
    // edge. One for every card of the editor: the top bar's buttons from its
    // card (above and below them, which makes the card HeightButtonSmall and
    // that twice, and from its right edge to Export; from its left to Home
    // too, where the system's title bar holds the window's own buttons), a
    // Hierarchy row from its card, a component card from the Inspector's, and
    // a component card's fields and buttons from it. Eight for the command
    // palette's field and rows, which stand further in. A function, so it
    // follows either when Home's settings popup changes it.
    inline float CardPadding(float gaps = 1.0f)
    {
        return (PanelGap * gaps) + StrokeRegular;
    }
    // How far text that starts at its box's left edge sits in from it, in
    // points: an input's text and caret, a switch's or a choice's value, a
    // read-only value from where a field would start, a Hierarchy row's name
    // from its row, a component card's name and labels from the card, an
    // Add Component kind from its row, "Nothing selected" where the title's
    // name would be.
    extern float TextInset;

    // The scale every line of text in the side panel is drawn at, on the
    // font BendGUI loads at 64: a Hierarchy row's name, the Inspector's
    // title and Add Component, a component card's name, its labels and its
    // fields, and an Add Component kind.
    extern float LabelScale;

    // The height every button the editor draws is, in points, by what it
    // is. HeightButton is most of them: a popup's Close and Cancel,
    // the unbuilt notice's button, a command palette row, Export's Cancel,
    // the chat's copy. HeightButtonBig is Home's list and the API key's Enter,
    // and HeightButtonSmall the top bar's (and the Scene/Game toggle, the
    // project title's field and the trust prompt beside them, and Home's
    // Settings), the small delete
    // and Remove ones, a Hierarchy row, every box of the Inspector (its
    // fields, Add Component, the gizmo's modes), the Adjust popup's sky
    // colour row and Home's settings rows; a popup's dim is the window.
    extern float HeightButton;
    extern float HeightButtonBig;
    extern float HeightButtonSmall;

    // Every colour above, in the order Home's settings popup lists them
    // (EditorUIHomeScene::DrawSettingsPopup), with the value it starts at.
    // A colour added above is added in Theme.cpp's list too, or it cannot be
    // shown or changed.
    struct NamedColor
    {
        const char* group;
        const char* name;
        Vector4* color;
        Vector4 darkColor;
        Vector4 lightColor;
    };
    const std::vector<NamedColor>& AllColors();

    // Which palette the colours start at: the dark one, which the editor
    // opens in, or the light one. Kept in theme.json with the colours.
    enum class Appearance
    {
        Dark,
        Light,
    };
    Appearance CurrentAppearance();
    // Every colour that is still its palette's moves to the new palette's; one
    // changed from Home's settings popup stays as it was set.
    void SetAppearance(Appearance appearance);
    // "dark" or "light".
    const char* AppearanceName(Appearance appearance);

    // Which palette the person asked for: one of the two, or whichever the
    // system is in. Kept in theme.json; the editor's settings popup and the
    // set_appearance command change it.
    enum class AppearanceSetting
    {
        Dark,
        Light,
        System,
    };
    AppearanceSetting CurrentAppearanceSetting();
    // Dark and Light take their palette at once (SetAppearance); System takes
    // the system's, as SetSystemAppearance last gave it.
    void SetAppearanceSetting(AppearanceSetting setting);
    // The system's appearance, which the editor asks the OS for and hands in
    // before the theme loads and again whenever it changes. Taken as the
    // palette only while the setting is System; remembered either way.
    void SetSystemAppearance(Appearance appearance);
    // "dark", "light" or "system", as theme.json and set_appearance name it.
    const char* AppearanceSettingName(AppearanceSetting setting);
    // False, and outSetting left alone, for a name that is none of them.
    bool TryParseAppearanceSetting(const std::string& name, AppearanceSetting& outSetting);
    // The colour it starts at in the current appearance's palette: what
    // ResetColor puts back and what IsChanged compares against.
    Vector4 DefaultColor(const NamedColor& namedColor);

    // Change one colour by its name, for the whole app at once: every draw
    // reads these. False for a name that is not a colour.
    bool SetColor(const std::string& name, const Vector4& color);
    // Back to the value it starts at. False as SetColor is.
    bool ResetColor(const std::string& name);
    void ResetAllColors();
    bool IsChanged(const NamedColor& namedColor);

    // The stroke widths, in the order Home's settings popup lists them under
    // the colours, with the width each starts at. A width added above is
    // added in Theme.cpp's list too.
    struct NamedStroke
    {
        const char* name;
        float* width;
        float defaultWidth;
    };
    const std::vector<NamedStroke>& AllStrokes();

    // The widths a stroke may be set to, in points.
    constexpr float MinimumStroke = 0.0f;
    constexpr float MaximumStroke = 8.0f;

    // As SetColor and its kin are, for a width. False for a name that is not
    // a stroke, or a width outside MinimumStroke..MaximumStroke.
    bool SetStroke(const std::string& name, float width);
    bool ResetStroke(const std::string& name);
    void ResetAllStrokes();
    bool IsChanged(const NamedStroke& namedStroke);
    // The corner radii, in the order Home's settings popup lists them under
    // the strokes, with the radius each starts at. A radius added above is
    // added in Theme.cpp's list too.
    struct NamedRadius
    {
        const char* name;
        float* radius;
        float defaultRadius;
    };
    const std::vector<NamedRadius>& AllRadii();

    // The radii a corner may be set to, in points.
    constexpr float MinimumRadius = 0.0f;
    constexpr float MaximumRadius = 32.0f;

    // As SetStroke and its kin are, for a radius. False for a name that is
    // not a radius, or a radius outside MinimumRadius..MaximumRadius.
    bool SetRadius(const std::string& name, float radius);
    bool ResetRadius(const std::string& name);
    void ResetAllRadii();
    bool IsChanged(const NamedRadius& namedRadius);

    // The smoothing CornerSmoothing starts at, and the ones it may be set to.
    constexpr float DefaultCornerSmoothing = 0.7f;
    constexpr float MinimumCornerSmoothing = 0.0f;
    constexpr float MaximumCornerSmoothing = 1.0f;

    // As SetRadius and its kin are, for the smoothing. False for one outside
    // MinimumCornerSmoothing..MaximumCornerSmoothing.
    bool SetCornerSmoothing(float smoothing);
    void ResetCornerSmoothing();
    bool IsCornerSmoothingChanged();

    // The heights, in the order Home's settings popup lists them under the
    // radii, with the height each starts at. A height added above is added
    // in Theme.cpp's list too.
    struct NamedHeight
    {
        const char* name;
        float* height;
        float defaultHeight;
    };
    const std::vector<NamedHeight>& AllHeights();

    // The heights a button may be set to, in points.
    constexpr float MinimumHeight = 8.0f;
    constexpr float MaximumHeight = 96.0f;

    // As SetStroke and its kin are, for a height. False for a name that is
    // not a height, or a height outside MinimumHeight..MaximumHeight.
    bool SetHeight(const std::string& name, float height);
    bool ResetHeight(const std::string& name);
    void ResetAllHeights();
    bool IsChanged(const NamedHeight& namedHeight);

    // The spacings, in the order Home's settings popup lists them under the
    // heights, with the length each starts at. A spacing added above is
    // added in Theme.cpp's list too.
    struct NamedSpacing
    {
        const char* name;
        float* spacing;
        float defaultSpacing;
    };
    const std::vector<NamedSpacing>& AllSpacings();

    // The lengths a spacing may be set to, in points.
    constexpr float MinimumSpacing = 0.0f;
    constexpr float MaximumSpacing = 16.0f;

    // As SetStroke and its kin are, for a spacing. False for a name that is
    // not a spacing, or a length outside MinimumSpacing..MaximumSpacing.
    bool SetSpacing(const std::string& name, float spacing);
    bool ResetSpacing(const std::string& name);
    void ResetAllSpacings();
    bool IsChanged(const NamedSpacing& namedSpacing);

    // The spacings made of others: the name the editor calls it by, how it
    // is made, and its length now, for `n` when it takes a count of gaps (and
    // `n` is ignored when it does not). Not set by itself, so Home's settings
    // popup shows each under the spacings without a field to type in. One
    // added to Theme is added in Theme.cpp's list too.
    struct NamedDerivedSpacing
    {
        const char* name;
        const char* formula;
        bool takesCount;
        float (*spacing)(float n);
    };
    const std::vector<NamedDerivedSpacing>& AllDerivedSpacings();

    // A stroke's width, a corner's radius, a height or a spacing as a number of points,
    // "1.5" or "1.5 pt". False, and outPoints left alone, for anything else.
    bool TryParsePoints(const std::string& text, float& outPoints);

    // The Scene view's overlay colours above, as GameHost draws them
    // (GameHost::UseSceneViewColors).
    SceneViewColors CurrentSceneViewColors();

    // "#rrggbb", or "#rrggbbaa" for a colour that is not opaque (HexColor).
    std::string ToHex(const Vector4& color);
    // "#RRGGBB" or "#RRGGBBAA", the '#' optional. False, and outColor left
    // alone, for anything else.
    bool TryParseHex(const std::string& text, Vector4& outColor);

    // The appearance setting, when it is not the dark one, and the colours, widths and
    // radii that differ from where they start, as
    // {"version": 1, "appearance": "light", "colors": {"Border": "#3a3938", ...}, "strokes":
    // {"StrokeRegular": 1.5, ...}, "radii": {"RadiusButton": 12, ...}, "cornerSmoothing": 0.8,
    // "heights": {"HeightButton": 32, ...}, "spacings": {"WindowInset": 2, ...}}:
    // written whole, or removed when nothing
    // differs. Loading takes the appearance first, then sets each colour it
    // names against that palette and leaves the rest; a name it does not
    // know, or a value it cannot take, is skipped. A colour under a name it
    // once had (BackgroundDark, now Background) is read as the colour it is
    // now, and written back under the new name the next time it is saved.
    bool SaveTheme(const std::string& path);
    bool LoadTheme(const std::string& path);
    // Reads the file again when it was written, or removed, since this
    // editor last read or wrote it: another editor sharing the data folder
    // changed the theme (editor-tabs.md M1). Everything is put back where it
    // starts and the file's own values set over that. True when it was read.
    bool ReloadThemeIfChanged(const std::string& path);

#if defined(__APPLE__) && defined(__OBJC__)
    static inline NSColor* GetNSColor(const Vector4& color) {
        return [NSColor colorWithSRGBRed:color.r green:color.g blue:color.b alpha:color.a];
    }
    
    static inline NSColor* NSBackground() { return GetNSColor(Background); }
#endif

}
