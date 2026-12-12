#include "Contexts/Editor/UI/Theme.h"

#include "Infrastructure/HexColor.h"
#include "Infrastructure/SaveFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace Theme
{
    // The values every colour starts at, the dark palette. Changed only
    // through SetColor, ResetColor, SetAppearance and LoadTheme, so AllColors'
    // dark defaults, read on its first call, are these.
    Vector4 Background = Vector4(0.157f, 0.149f, 0.145f, 1.0f);
    Vector4 SceneBackground = Vector4(0.129f, 0.122f, 0.118f, 1.0f);
    // 31302F: what a border looked like on a display at 100 % while its 0.5
    // point stroke was half a pixel there and drawn at half of 3A3938. A
    // stroke is whole pixels now (BendGUI), so the colour itself is that one.
    Vector4 Border = Vector4(0.192f, 0.188f, 0.184f, 1.0f);
    Vector4 BorderLight = Vector4(0.247f, 0.243f, 0.239f, 1.0f);
    Vector4 Button = Vector4(0.141f, 0.133f, 0.129f, 1.0f);
    Vector4 ButtonHover = Vector4(0.176f, 0.169f, 0.165f, 1.0f);
    Vector4 TextLightGray = Vector4(0.8f, 0.8f, 0.8f, 1.0f);
    Vector4 TextGray = Vector4(0.6f, 0.6f, 0.6f, 1.0f);
    Vector4 AppSign = Vector4(0.247f, 0.612f, 0.698f, 1.0f);
    Vector4 AxisX = Vector4(0.83f, 0.33f, 0.33f, 1.0f);
    Vector4 AxisY = Vector4(0.48f, 0.82f, 0.38f, 1.0f);
    Vector4 AxisZ = Vector4(0.33f, 0.50f, 0.85f, 1.0f);
    Vector4 GridMinor = Vector4(0.42f, 0.42f, 0.45f, 1.0f);
    Vector4 GridMajor = Vector4(0.58f, 0.58f, 0.62f, 1.0f);
    Vector4 GizmoX = Vector4(0.90f, 0.32f, 0.36f, 1.0f);
    Vector4 GizmoY = Vector4(0.48f, 0.82f, 0.38f, 1.0f);
    Vector4 GizmoZ = Vector4(0.36f, 0.56f, 0.95f, 1.0f);
    Vector4 GizmoHeld = Vector4(1.0f, 0.86f, 0.42f, 1.0f);
    Vector4 Selection = Vector4(1.0f, 0.624f, 0.290f, 1.0f);
    Vector4 ColliderOutline = Vector4(0.878f, 0.439f, 1.0f, 1.0f);
    Vector4 CameraOutline = Vector4(0.9f, 0.9f, 0.9f, 1.0f);
    Vector4 CameraOutlineIdle = Vector4(0.5f, 0.5f, 0.5f, 1.0f);
    Vector4 Dim = Vector4(0.0f, 0.0f, 0.0f, 0.65f);
    Vector4 PointerShadow = Vector4(0.0f, 0.0f, 0.0f, 0.3f);
    Vector4 MenuShadow = Vector4(0.0f, 0.0f, 0.0f, 0.4f);
    Vector4 TextSelection = Vector4(0.2f, 0.5f, 1.0f, 0.5f);
    Vector4 StatusConnected = Vector4(0.322f, 0.749f, 0.416f, 1.0f);
    Vector4 StatusWaiting = Vector4(0.878f, 0.639f, 0.235f, 1.0f);
    Vector4 StatusDown = Vector4(0.863f, 0.353f, 0.314f, 1.0f);

    float StrokeRegular = 0.5f;

    float RadiusButton = 9.0f;
    float RadiusButtonBig = 12.0f;
    float RadiusButtonSmall = 6.0f;
    float RadiusPanel = 13.0f;

    float CornerSmoothing = DefaultCornerSmoothing;

    float HeightButton = 26.0f;
    float HeightButtonBig = 40.0f;
    float HeightButtonSmall = 23.0f;

    float PanelGap = 3.0f;
    float WindowInset = 1.0f;
    float TextInset = 8.0f;

    float LabelScale = 0.45f;

    namespace
    {
        Appearance currentAppearance = Appearance::Dark;
        AppearanceSetting currentSetting = AppearanceSetting::Dark;
        Appearance systemAppearance = Appearance::Dark;

        // A colour of the light palette, as 0xRRGGBB and an opacity.
        Vector4 Light(unsigned int rgb, float alpha = 1.0f)
        {
            return Vector4(static_cast<float>((rgb >> 16) & 0xff) / 255.0f, static_cast<float>((rgb >> 8) & 0xff) / 255.0f,
                           static_cast<float>(rgb & 0xff) / 255.0f, alpha);
        }
    }

    const std::vector<NamedColor>& AllColors()
    {
        // Made on the first call, at run time, after every colour above has
        // its starting value: that value is each one's dark default. The light
        // palette beside it is warm neutrals as the dark one is, every
        // relation between them kept (a button sunk a step below the
        // background, its hover a step further, the stronger border the one
        // further from the background), its text at least 4.5:1 against the
        // background, and the accent and the Scene view's lines deepened to
        // hold up against a light ground.
        static const std::vector<NamedColor> colors = {
            {"General", "Background", &Background, Background, Light(0xfafaf9)},
            {"General", "Border", &Border, Border, Light(0xe4e2df)},
            {"General", "BorderLight", &BorderLight, BorderLight, Light(0xd6d3d0)},
            {"General", "Button", &Button, Button, Light(0xf0efed)},
            {"General", "ButtonHover", &ButtonHover, ButtonHover, Light(0xe7e5e2)},
            {"General", "StatusConnected", &StatusConnected, StatusConnected, Light(0x2f9e4f)},
            {"General", "StatusWaiting", &StatusWaiting, StatusWaiting, Light(0xd98e04)},
            {"General", "StatusDown", &StatusDown, StatusDown, Light(0xd64541)},
            {"General", "Dim", &Dim, Dim, Light(0x1c1917, 0.32f)},
            {"General", "PointerShadow", &PointerShadow, PointerShadow, Light(0x000000, 0.25f)},
            {"General", "MenuShadow", &MenuShadow, MenuShadow, Light(0x000000, 0.14f)},
            {"General", "AppSign", &AppSign, AppSign, Light(0x23819a)},
            {"Text", "TextLightGray", &TextLightGray, TextLightGray, Light(0x292524)},
            {"Text", "TextGray", &TextGray, TextGray, Light(0x736d68)},
            {"Text", "TextSelection", &TextSelection, TextSelection, Light(0x3380ff, 0.28f)},
            {"Scene view", "SceneBackground", &SceneBackground, SceneBackground, Light(0xf0f0ee)},
            {"Scene view", "AxisX", &AxisX, AxisX, Light(0xd63c3c)},
            {"Scene view", "AxisY", &AxisY, AxisY, Light(0x43a535)},
            {"Scene view", "AxisZ", &AxisZ, AxisZ, Light(0x336cd6)},
            {"Scene view", "GridMinor", &GridMinor, GridMinor, Light(0x8f8a86)},
            {"Scene view", "GridMajor", &GridMajor, GridMajor, Light(0x6b6662)},
            {"Scene view", "GizmoX", &GizmoX, GizmoX, Light(0xe0393e)},
            {"Scene view", "GizmoY", &GizmoY, GizmoY, Light(0x3f9f31)},
            {"Scene view", "GizmoZ", &GizmoZ, GizmoZ, Light(0x2f6fe8)},
            {"Scene view", "GizmoHeld", &GizmoHeld, GizmoHeld, Light(0xe8a300)},
            {"Scene view", "Selection", &Selection, Selection, Light(0xf57c00)},
            {"Scene view", "ColliderOutline", &ColliderOutline, ColliderOutline, Light(0xa63fd6)},
            {"Scene view", "CameraOutline", &CameraOutline, CameraOutline, Light(0x3d3936)},
            {"Scene view", "CameraOutlineIdle", &CameraOutlineIdle, CameraOutlineIdle, Light(0xa8a29e)},
        };
        return colors;
    }

    Appearance CurrentAppearance()
    {
        return currentAppearance;
    }

    const char* AppearanceName(Appearance appearance)
    {
        return appearance == Appearance::Light ? "light" : "dark";
    }

    AppearanceSetting CurrentAppearanceSetting()
    {
        return currentSetting;
    }

    void SetAppearanceSetting(AppearanceSetting setting)
    {
        currentSetting = setting;
        if (setting == AppearanceSetting::System)
        {
            SetAppearance(systemAppearance);
        }
        else
        {
            SetAppearance(setting == AppearanceSetting::Light ? Appearance::Light : Appearance::Dark);
        }
    }

    void SetSystemAppearance(Appearance appearance)
    {
        systemAppearance = appearance;
        if (currentSetting == AppearanceSetting::System)
        {
            SetAppearance(appearance);
        }
    }

    const char* AppearanceSettingName(AppearanceSetting setting)
    {
        switch (setting)
        {
            case AppearanceSetting::Light:
                return "light";
            case AppearanceSetting::System:
                return "system";
            case AppearanceSetting::Dark:
            default:
                return "dark";
        }
    }

    bool TryParseAppearanceSetting(const std::string& name, AppearanceSetting& outSetting)
    {
        if (name == "dark")
        {
            outSetting = AppearanceSetting::Dark;
            return true;
        }
        if (name == "light")
        {
            outSetting = AppearanceSetting::Light;
            return true;
        }
        if (name == "system")
        {
            outSetting = AppearanceSetting::System;
            return true;
        }
        return false;
    }

    Vector4 DefaultColor(const NamedColor& namedColor)
    {
        return currentAppearance == Appearance::Light ? namedColor.lightColor : namedColor.darkColor;
    }

    const std::vector<NamedStroke>& AllStrokes()
    {
        // Made on the first call, as AllColors is, so each default is the
        // width above.
        static const std::vector<NamedStroke> strokes = {
            {"StrokeRegular", &StrokeRegular, StrokeRegular},
        };
        return strokes;
    }

    const std::vector<NamedRadius>& AllRadii()
    {
        // Made on the first call, as AllColors is, so each default is the
        // radius above.
        static const std::vector<NamedRadius> radii = {
            {"RadiusButton", &RadiusButton, RadiusButton},
            {"RadiusButtonBig", &RadiusButtonBig, RadiusButtonBig},
            {"RadiusButtonSmall", &RadiusButtonSmall, RadiusButtonSmall},
            {"RadiusPanel", &RadiusPanel, RadiusPanel},
        };
        return radii;
    }

    const std::vector<NamedHeight>& AllHeights()
    {
        // Made on the first call, as AllColors is, so each default is the
        // height above.
        static const std::vector<NamedHeight> heights = {
            {"HeightButton", &HeightButton, HeightButton},
            {"HeightButtonBig", &HeightButtonBig, HeightButtonBig},
            {"HeightButtonSmall", &HeightButtonSmall, HeightButtonSmall},
        };
        return heights;
    }

    const std::vector<NamedSpacing>& AllSpacings()
    {
        // Made on the first call, as AllColors is, so each default is the
        // spacing above.
        static const std::vector<NamedSpacing> spacings = {
            {"PanelGap", &PanelGap, PanelGap},
            {"WindowInset", &WindowInset, WindowInset},
            {"TextInset", &TextInset, TextInset},
        };
        return spacings;
    }

    const std::vector<NamedDerivedSpacing>& AllDerivedSpacings()
    {
        static const std::vector<NamedDerivedSpacing> derivedSpacings = {
            {"WindowPadding()", "PanelGap + WindowInset", false, [](float)
             {
                 return WindowPadding();
             }},
            {"CardPadding(n)", "PanelGap x n + StrokeRegular", true, [](float n)
             {
                 return CardPadding(n);
             }},
        };
        return derivedSpacings;
    }

    namespace
    {
        const NamedSpacing* FindSpacing(const std::string& name)
        {
            for (const NamedSpacing& namedSpacing : AllSpacings())
            {
                if (name == namedSpacing.name)
                {
                    return &namedSpacing;
                }
            }
            return nullptr;
        }

        const NamedHeight* FindHeight(const std::string& name)
        {
            for (const NamedHeight& namedHeight : AllHeights())
            {
                if (name == namedHeight.name)
                {
                    return &namedHeight;
                }
            }
            return nullptr;
        }

        const NamedRadius* FindRadius(const std::string& name)
        {
            for (const NamedRadius& namedRadius : AllRadii())
            {
                if (name == namedRadius.name)
                {
                    return &namedRadius;
                }
            }
            return nullptr;
        }

        const NamedStroke* FindStroke(const std::string& name)
        {
            for (const NamedStroke& namedStroke : AllStrokes())
            {
                if (name == namedStroke.name)
                {
                    return &namedStroke;
                }
            }
            return nullptr;
        }

        const NamedColor* FindColor(const std::string& name)
        {
            for (const NamedColor& namedColor : AllColors())
            {
                if (name == namedColor.name)
                {
                    return &namedColor;
                }
            }
            return nullptr;
        }

        // A colour's name as it is now, for one theme.json may still give
        // under a name it had before.
        std::string CurrentColorName(const std::string& name)
        {
            if (name == "BackgroundDark")
            {
                return "Background";
            }
            return name;
        }

        int ChannelByte(float value)
        {
            return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
        }

        bool SameColor(const Vector4& first, const Vector4& second)
        {
            return ChannelByte(first.r) == ChannelByte(second.r) && ChannelByte(first.g) == ChannelByte(second.g) &&
                   ChannelByte(first.b) == ChannelByte(second.b) && ChannelByte(first.a) == ChannelByte(second.a);
        }
    }

    bool SetColor(const std::string& name, const Vector4& color)
    {
        const NamedColor* namedColor = FindColor(name);
        if (namedColor == nullptr)
        {
            return false;
        }
        *namedColor->color = color;
        return true;
    }

    bool ResetColor(const std::string& name)
    {
        const NamedColor* namedColor = FindColor(name);
        if (namedColor == nullptr)
        {
            return false;
        }
        *namedColor->color = DefaultColor(*namedColor);
        return true;
    }

    void ResetAllColors()
    {
        for (const NamedColor& namedColor : AllColors())
        {
            *namedColor.color = DefaultColor(namedColor);
        }
    }

    bool IsChanged(const NamedColor& namedColor)
    {
        return !SameColor(*namedColor.color, DefaultColor(namedColor));
    }

    void SetAppearance(Appearance appearance)
    {
        if (appearance == currentAppearance)
        {
            return;
        }
        // Which colours were changed is asked of the palette they were changed
        // from, before the appearance moves.
        for (const NamedColor& namedColor : AllColors())
        {
            if (!IsChanged(namedColor))
            {
                *namedColor.color = appearance == Appearance::Light ? namedColor.lightColor : namedColor.darkColor;
            }
        }
        currentAppearance = appearance;
    }

    bool SetStroke(const std::string& name, float width)
    {
        const NamedStroke* namedStroke = FindStroke(name);
        if (namedStroke == nullptr || !(width >= MinimumStroke && width <= MaximumStroke))
        {
            return false;
        }
        *namedStroke->width = width;
        return true;
    }

    bool ResetStroke(const std::string& name)
    {
        const NamedStroke* namedStroke = FindStroke(name);
        if (namedStroke == nullptr)
        {
            return false;
        }
        *namedStroke->width = namedStroke->defaultWidth;
        return true;
    }

    void ResetAllStrokes()
    {
        for (const NamedStroke& namedStroke : AllStrokes())
        {
            *namedStroke.width = namedStroke.defaultWidth;
        }
    }

    bool IsChanged(const NamedStroke& namedStroke)
    {
        return std::fabs(*namedStroke.width - namedStroke.defaultWidth) > 0.0001f;
    }

    bool SetRadius(const std::string& name, float radius)
    {
        const NamedRadius* namedRadius = FindRadius(name);
        if (namedRadius == nullptr || !(radius >= MinimumRadius && radius <= MaximumRadius))
        {
            return false;
        }
        *namedRadius->radius = radius;
        return true;
    }

    bool ResetRadius(const std::string& name)
    {
        const NamedRadius* namedRadius = FindRadius(name);
        if (namedRadius == nullptr)
        {
            return false;
        }
        *namedRadius->radius = namedRadius->defaultRadius;
        return true;
    }

    void ResetAllRadii()
    {
        for (const NamedRadius& namedRadius : AllRadii())
        {
            *namedRadius.radius = namedRadius.defaultRadius;
        }
    }

    bool IsChanged(const NamedRadius& namedRadius)
    {
        return std::fabs(*namedRadius.radius - namedRadius.defaultRadius) > 0.0001f;
    }

    bool SetCornerSmoothing(float smoothing)
    {
        if (!(smoothing >= MinimumCornerSmoothing && smoothing <= MaximumCornerSmoothing))
        {
            return false;
        }
        CornerSmoothing = smoothing;
        return true;
    }

    void ResetCornerSmoothing()
    {
        CornerSmoothing = DefaultCornerSmoothing;
    }

    bool IsCornerSmoothingChanged()
    {
        return std::fabs(CornerSmoothing - DefaultCornerSmoothing) > 0.0001f;
    }

    bool SetHeight(const std::string& name, float height)
    {
        const NamedHeight* namedHeight = FindHeight(name);
        if (namedHeight == nullptr || !(height >= MinimumHeight && height <= MaximumHeight))
        {
            return false;
        }
        *namedHeight->height = height;
        return true;
    }

    bool ResetHeight(const std::string& name)
    {
        const NamedHeight* namedHeight = FindHeight(name);
        if (namedHeight == nullptr)
        {
            return false;
        }
        *namedHeight->height = namedHeight->defaultHeight;
        return true;
    }

    void ResetAllHeights()
    {
        for (const NamedHeight& namedHeight : AllHeights())
        {
            *namedHeight.height = namedHeight.defaultHeight;
        }
    }

    bool IsChanged(const NamedHeight& namedHeight)
    {
        return std::fabs(*namedHeight.height - namedHeight.defaultHeight) > 0.0001f;
    }

    bool SetSpacing(const std::string& name, float spacing)
    {
        const NamedSpacing* namedSpacing = FindSpacing(name);
        if (namedSpacing == nullptr || !(spacing >= MinimumSpacing && spacing <= MaximumSpacing))
        {
            return false;
        }
        *namedSpacing->spacing = spacing;
        return true;
    }

    bool ResetSpacing(const std::string& name)
    {
        const NamedSpacing* namedSpacing = FindSpacing(name);
        if (namedSpacing == nullptr)
        {
            return false;
        }
        *namedSpacing->spacing = namedSpacing->defaultSpacing;
        return true;
    }

    void ResetAllSpacings()
    {
        for (const NamedSpacing& namedSpacing : AllSpacings())
        {
            *namedSpacing.spacing = namedSpacing.defaultSpacing;
        }
    }

    bool IsChanged(const NamedSpacing& namedSpacing)
    {
        return std::fabs(*namedSpacing.spacing - namedSpacing.defaultSpacing) > 0.0001f;
    }

    bool TryParsePoints(const std::string& text, float& outPoints)
    {
        std::string number = text;
        size_t unit = number.find("pt");
        if (unit != std::string::npos)
        {
            number = number.substr(0, unit);
        }
        while (!number.empty() && std::isspace(static_cast<unsigned char>(number.back())) != 0)
        {
            number.pop_back();
        }
        if (number.empty())
        {
            return false;
        }
        char* end = nullptr;
        float points = std::strtof(number.c_str(), &end);
        if (end != number.c_str() + number.size())
        {
            return false;
        }
        outPoints = points;
        return true;
    }

    SceneViewColors CurrentSceneViewColors()
    {
        SceneViewColors colors;
        colors.axisX = AxisX;
        colors.axisZ = AxisZ;
        colors.gridMinor = GridMinor;
        colors.gridMajor = GridMajor;
        colors.gizmoX = GizmoX;
        colors.gizmoY = GizmoY;
        colors.gizmoZ = GizmoZ;
        colors.gizmoHeld = GizmoHeld;
        colors.selection = Selection;
        colors.colliderOutline = ColliderOutline;
        colors.cameraOutline = CameraOutline;
        colors.cameraOutlineIdle = CameraOutlineIdle;
        return colors;
    }

    std::string ToHex(const Vector4& color)
    {
        return HexColor::Format(color);
    }

    bool TryParseHex(const std::string& text, Vector4& outColor)
    {
        return HexColor::TryParse(text, outColor);
    }

    namespace
    {
        // The theme file as this editor last read or wrote it, empty for no
        // file: what ReloadThemeIfChanged compares with. Its bytes, not its
        // time: a sibling's write landing between this editor's write and a
        // look at the file's time would be taken for this editor's own.
        std::string g_themeSeen;

        std::string ThemeFileBytes(const std::string& path)
        {
            std::string bytes;
            SaveFiles::Read(path, bytes);
            return bytes;
        }
    }

    bool SaveTheme(const std::string& path)
    {
        nlohmann::json changedColors = nlohmann::json::object();
        for (const NamedColor& namedColor : AllColors())
        {
            if (IsChanged(namedColor))
            {
                changedColors[namedColor.name] = ToHex(*namedColor.color);
            }
        }
        nlohmann::json changedStrokes = nlohmann::json::object();
        for (const NamedStroke& namedStroke : AllStrokes())
        {
            if (IsChanged(namedStroke))
            {
                changedStrokes[namedStroke.name] = *namedStroke.width;
            }
        }
        nlohmann::json changedRadii = nlohmann::json::object();
        for (const NamedRadius& namedRadius : AllRadii())
        {
            if (IsChanged(namedRadius))
            {
                changedRadii[namedRadius.name] = *namedRadius.radius;
            }
        }
        nlohmann::json changedHeights = nlohmann::json::object();
        for (const NamedHeight& namedHeight : AllHeights())
        {
            if (IsChanged(namedHeight))
            {
                changedHeights[namedHeight.name] = *namedHeight.height;
            }
        }
        nlohmann::json changedSpacings = nlohmann::json::object();
        for (const NamedSpacing& namedSpacing : AllSpacings())
        {
            if (IsChanged(namedSpacing))
            {
                changedSpacings[namedSpacing.name] = *namedSpacing.spacing;
            }
        }

        bool isDarkSetting = currentSetting == AppearanceSetting::Dark;
        std::error_code error;
        if (isDarkSetting && changedColors.empty() && changedStrokes.empty() && changedRadii.empty() &&
            !IsCornerSmoothingChanged() && changedHeights.empty() && changedSpacings.empty())
        {
            std::filesystem::remove(path, error);
            g_themeSeen.clear();
            return !error;
        }

        nlohmann::json file = {{"version", 1}};
        if (!isDarkSetting)
        {
            file["appearance"] = AppearanceSettingName(currentSetting);
        }
        if (!changedColors.empty())
        {
            file["colors"] = changedColors;
        }
        if (!changedStrokes.empty())
        {
            file["strokes"] = changedStrokes;
        }
        if (!changedRadii.empty())
        {
            file["radii"] = changedRadii;
        }
        if (IsCornerSmoothingChanged())
        {
            // To the thousandth, so 0.8 is written as 0.8 rather than as the
            // float nearest it.
            file["cornerSmoothing"] = std::round(static_cast<double>(CornerSmoothing) * 1000.0) / 1000.0;
        }
        if (!changedHeights.empty())
        {
            file["heights"] = changedHeights;
        }
        if (!changedSpacings.empty())
        {
            file["spacings"] = changedSpacings;
        }
        // Whole, since another editor sharing this data folder may be reading
        // it (editor-tabs.md M1).
        std::string bytes = file.dump(2) + "\n";
        std::string writeError;
        bool isWritten = SaveFiles::WriteAtomically(path, bytes, 0, writeError);
        g_themeSeen = bytes;
        return isWritten;
    }

    bool LoadTheme(const std::string& path)
    {
        std::string bytes;
        bool isRead = SaveFiles::Read(path, bytes);
        g_themeSeen = isRead ? bytes : std::string();
        if (!isRead)
        {
            return false;
        }
        nlohmann::json file = nlohmann::json::parse(bytes, nullptr, false);
        if (file.is_discarded() || !file.is_object())
        {
            return false;
        }
        // Before the colours, so a colour the file names is compared with,
        // and reset to, the palette it was changed from.
        AppearanceSetting setting = AppearanceSetting::Dark;
        if (file.contains("appearance") && file["appearance"].is_string())
        {
            TryParseAppearanceSetting(file["appearance"].get<std::string>(), setting);
        }
        SetAppearanceSetting(setting);
        if (file.contains("colors") && file["colors"].is_object())
        {
            for (const auto& [name, value] : file["colors"].items())
            {
                Vector4 color;
                if (value.is_string() && TryParseHex(value.get<std::string>(), color))
                {
                    SetColor(CurrentColorName(name), color);
                }
            }
        }
        if (file.contains("strokes") && file["strokes"].is_object())
        {
            for (const auto& [name, value] : file["strokes"].items())
            {
                if (value.is_number())
                {
                    SetStroke(name, value.get<float>());
                }
            }
        }
        if (file.contains("radii") && file["radii"].is_object())
        {
            for (const auto& [name, value] : file["radii"].items())
            {
                if (value.is_number())
                {
                    SetRadius(name, value.get<float>());
                }
            }
        }
        if (file.contains("cornerSmoothing") && file["cornerSmoothing"].is_number())
        {
            SetCornerSmoothing(file["cornerSmoothing"].get<float>());
        }
        if (file.contains("heights") && file["heights"].is_object())
        {
            for (const auto& [name, value] : file["heights"].items())
            {
                if (value.is_number())
                {
                    SetHeight(name, value.get<float>());
                }
            }
        }
        if (file.contains("spacings") && file["spacings"].is_object())
        {
            for (const auto& [name, value] : file["spacings"].items())
            {
                if (value.is_number())
                {
                    SetSpacing(name, value.get<float>());
                }
            }
        }
        return true;
    }

    bool ReloadThemeIfChanged(const std::string& path)
    {
        if (ThemeFileBytes(path) == g_themeSeen)
        {
            return false;
        }
        // Everything back where it starts first, as the file names only what
        // differs, and no file at all is the theme as it starts.
        SetAppearanceSetting(AppearanceSetting::Dark);
        ResetAllColors();
        ResetAllStrokes();
        ResetAllRadii();
        ResetCornerSmoothing();
        ResetAllHeights();
        ResetAllSpacings();
        LoadTheme(path);
        return true;
    }
}
