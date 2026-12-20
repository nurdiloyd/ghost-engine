// What the modelling panel shows of a step (modelling-pipeline.md M4 b): its
// pictures, read on threads into the editor's textures; a set's look with its
// parts' boxes; the sheet with its grid of centimetres; the review's sheet and
// model wiped or blended; the measure's table; a brief or a parts breakdown as
// text; and a picture opened over the viewport. What the browser app's step
// view showed (the browser app's renderView), drawn by the editor.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/WindowService.h"

#include <glad/glad.h>
// BendGUI's stb_image, whose code its BendGUI.cpp holds (with UTF-8 paths on
// Windows): the editor links it.
#include <stb/stb_image.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    // A picture in the card is read at most this many pixels on its long
    // side; one opened over the viewport, at most this.
    const int PanelPictureSide = 2048;
    const int OpenPictureSide = 4096;
    // Pictures read at once, and how long one not drawn is kept.
    const int PictureLoadsAtOnce = 2;
    const auto PictureKeptFor = std::chrono::seconds(15);
    // review.jpg is the sheet on its left and the model laid out the same on
    // its right, this many pixels between (review-sheet.py).
    const int ReviewGap = 8;

    enum Crop
    {
        Whole = 0,
        ReviewSheet = 1,
        ReviewModel = 2
    };

    std::string TextOf(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return "";
        }
        return object[key].get<std::string>();
    }

    std::string NumberText(const nlohmann::json& value, const char* format = "%g")
    {
        if (!value.is_number())
        {
            return value.is_string() ? value.get<std::string>() : value.dump();
        }
        char written[32];
        std::snprintf(written, sizeof(written), format, value.get<double>());
        return written;
    }

    struct LandedPicture
    {
        std::string key;
        std::vector<unsigned char> pixels;
        int width = 0;
        int height = 0;
        std::string problem;
        double seconds = 0.0;
    };

    // Reads a picture, takes its half of a review, and makes it no more than
    // maxSide on its long side by averaging whole blocks of its pixels.
    LandedPicture DecodePicture(const std::string& key, const std::string& path, int crop, int maxSide)
    {
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        LandedPicture landed;
        landed.key = key;
        stbi_set_flip_vertically_on_load_thread(0);
        int width = 0;
        int height = 0;
        int channels = 0;
        unsigned char* data = stbi_load(path.c_str(), &width, &height, &channels, 4);
        if (data == nullptr)
        {
            const char* reason = stbi_failure_reason();
            landed.problem = std::string("could not read it: ") + (reason != nullptr ? reason : "unknown");
            return landed;
        }
        int left = 0;
        int cropWidth = width;
        if (crop != Whole)
        {
            cropWidth = std::max((width - ReviewGap) / 2, 1);
            left = crop == ReviewSheet ? 0 : std::min(cropWidth + ReviewGap, width - cropWidth);
        }
        int factor = std::max(1, (int)std::ceil((double)std::max(cropWidth, height) / (double)maxSide));
        int outWidth = std::max(cropWidth / factor, 1);
        int outHeight = std::max(height / factor, 1);
        landed.pixels.resize((size_t)outWidth * (size_t)outHeight * 4);
        unsigned int area = (unsigned int)(factor * factor);
        for (int row = 0; row < outHeight; ++row)
        {
            for (int column = 0; column < outWidth; ++column)
            {
                unsigned int sum[4] = {0, 0, 0, 0};
                for (int down = 0; down < factor; ++down)
                {
                    const unsigned char* source =
                        data + (((size_t)(row * factor + down) * (size_t)width) + (size_t)(left + column * factor)) * 4;
                    for (int across = 0; across < factor; ++across)
                    {
                        for (int channel = 0; channel < 4; ++channel)
                        {
                            sum[channel] += source[across * 4 + channel];
                        }
                    }
                }
                unsigned char* target = &landed.pixels[((size_t)row * (size_t)outWidth + (size_t)column) * 4];
                for (int channel = 0; channel < 4; ++channel)
                {
                    target[channel] = (unsigned char)(sum[channel] / area);
                }
            }
        }
        stbi_image_free(data);
        landed.width = outWidth;
        landed.height = outHeight;
        landed.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        return landed;
    }

    // The sheet's centimetres over its five views (the browser app's drawGrid): lines
    // at least nine points apart on the screen (1, 2, 5, 10, 20 or 50 cm),
    // numbers on every line at least 34 apart; each view's name at its top
    // right. scale is screen points per pixel of the full-size sheet.
    void DrawSheetGrid(const nlohmann::json& grid, float originX, float originY, float scale)
    {
        if (!grid.is_object() || !grid.contains("views"))
        {
            return;
        }
        const glm::vec4 colors[3] = {glm::vec4(0.0f, 0.43f, 0.94f, 0.22f), glm::vec4(0.0f, 0.43f, 0.94f, 0.5f),
                                     glm::vec4(0.0f, 0.43f, 0.94f, 0.85f)};
        const float widths[3] = {0.8f, 1.1f, 1.4f};
        float labelScale = Theme::LabelScale * 0.72f;
        auto line = [&](float x0, float y0, float x1, float y1, int weight)
        {
            float screenX0 = originX + x0 * scale;
            float screenY0 = originY + y0 * scale;
            float screenX1 = originX + x1 * scale;
            float screenY1 = originY + y1 * scale;
            float thickness = widths[weight];
            if (screenX0 == screenX1)
            {
                BendGUI::DrawPanel(screenX0 - thickness * 0.5f, screenY0, thickness, screenY1 - screenY0, colors[weight]);
            }
            else
            {
                BendGUI::DrawPanel(screenX0, screenY0 - thickness * 0.5f, screenX1 - screenX0, thickness, colors[weight]);
            }
        };
        auto label = [&](const std::string& text, float screenX, float screenY)
        {
            float width = BendGUI::GetTextWidth(text, labelScale);
            float height = 12.0f;
            BendGUI::DrawPanel(screenX - 2.0f, screenY - 1.0f, width + 4.0f, height, glm::vec4(1.0f, 1.0f, 1.0f, 0.8f));
            BendGUI::DrawText(text, screenX, BendGUI::GetCenteredTextBaseline(screenY - 1.0f + height * 0.5f, labelScale),
                              labelScale, glm::vec4(0.0f, 0.31f, 0.75f, 1.0f));
        };
        for (auto view = grid["views"].begin(); view != grid["views"].end(); ++view)
        {
            const nlohmann::json& found = view.value();
            if (!found.contains("box") || !found.contains("origin") || !found.contains("pixelsPerMetre"))
            {
                continue;
            }
            float x0 = found["box"][0].get<float>();
            float y0 = found["box"][1].get<float>();
            float x1 = found["box"][2].get<float>();
            float y1 = found["box"][3].get<float>();
            float middle = found["origin"][0].get<float>();
            float start = found["origin"][1].get<float>();
            float pixelsPerMetre = found["pixelsPerMetre"].get<float>();
            // A plan (the top, or the bottom on a sheet drawn since 2026-12-20)
            // is measured from its middle both ways, not up from a ground line.
            bool isTop = found.value("plan", view.key() == "top" || view.key() == "bottom");
            float onScreen = pixelsPerMetre * scale;
            if (onScreen <= 0.0f)
            {
                continue;
            }
            int centimetres = 100;
            for (int value : {1, 2, 5, 10, 20, 50})
            {
                if ((float)value / 100.0f * onScreen >= 9.0f)
                {
                    centimetres = value;
                    break;
                }
            }
            int every = 10;
            for (int count : {1, 2, 5, 10})
            {
                if ((float)(count * centimetres) / 100.0f * onScreen >= 34.0f)
                {
                    every = count;
                    break;
                }
            }
            float step = (float)centimetres / 100.0f * pixelsPerMetre;
            float padX = (x1 - x0) * 0.1f;
            float padY = (y1 - y0) * 0.1f;
            float left = x0 - padX;
            float right = x1 + padX;
            float top = y0 - padY;
            float bottom = isTop ? y1 + padY : y1;
            for (int k = (int)std::ceil((left - middle) / step); middle + (float)k * step <= right; ++k)
            {
                float x = middle + (float)k * step;
                int weight = k == 0 ? 2 : (k % every == 0 ? 1 : 0);
                line(x, top, x, bottom, weight);
                if (k % every == 0)
                {
                    label(std::to_string(k * centimetres), originX + x * scale + 3.0f, originY + bottom * scale + 4.0f);
                }
            }
            int firstRow = isTop ? (int)std::ceil((top - start) / step) : 0;
            for (int k = firstRow;; ++k)
            {
                float y = start + (isTop ? (float)k : -(float)k) * step;
                if (y < top || y > bottom)
                {
                    break;
                }
                int weight = k == 0 ? 2 : (k % every == 0 ? 1 : 0);
                line(left, y, right, y, weight);
                if (k % every == 0 && k != 0)
                {
                    label(std::to_string(k * centimetres), originX + left * scale + 3.0f, originY + y * scale + 3.0f);
                }
            }
            std::string name = view.key() + " · cm";
            label(name, originX + right * scale - BendGUI::GetTextWidth(name, labelScale) - 5.0f, originY + top * scale + 3.0f);
        }
    }
}

struct EditorUIProjectScene::ModellingPictureLoads
{
    std::mutex lock;
    int running = 0;
    std::vector<LandedPicture> landed;
};

std::pair<int, int> EditorUIProjectScene::ModellingPictureSize(const std::string& path, const std::string& version)
{
    std::string key = path + "|" + version;
    auto found = modelling.pictureSizes.find(key);
    if (found != modelling.pictureSizes.end())
    {
        return found->second;
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    if (stbi_info(path.c_str(), &width, &height, &channels) == 0)
    {
        width = 0;
        height = 0;
    }
    modelling.pictureSizes[key] = {width, height};
    return {width, height};
}

const std::string& EditorUIProjectScene::ModellingFileText(const std::string& path, const std::string& version)
{
    std::string key = path + "|" + version;
    auto found = modelling.texts.find(key);
    if (found != modelling.texts.end())
    {
        return found->second;
    }
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    std::stringstream read;
    if (file)
    {
        read << file.rdbuf();
    }
    return modelling.texts[key] = read.str();
}

const EditorUIProjectScene::ModellingPanel::Picture* EditorUIProjectScene::ModellingPictureFor(
    const std::string& path, const std::string& version, int crop, int maxSide)
{
    std::string key = path + "|" + version + "|" + std::to_string(crop) + "|" + std::to_string(maxSide);
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    auto found = modelling.pictures.find(key);
    if (found == modelling.pictures.end())
    {
        ModellingPanel::Picture asked;
        asked.path = path;
        asked.crop = crop;
        asked.maxSide = maxSide;
        asked.lastDrawn = now;
        found = modelling.pictures.emplace(key, asked).first;
    }
    found->second.lastDrawn = now;
    return &found->second;
}

void EditorUIProjectScene::UpdateModellingPictures()
{
    if (!modelling.pictureLoads)
    {
        modelling.pictureLoads = std::make_shared<ModellingPictureLoads>();
    }
    std::shared_ptr<ModellingPictureLoads> shared = modelling.pictureLoads;
    std::vector<LandedPicture> landed;
    int running = 0;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        landed.swap(shared->landed);
        running = shared->running;
    }

    // The ones read: made textures here, on the main thread, with their
    // smaller sizes for a picture drawn smaller than it is.
    for (LandedPicture& picture : landed)
    {
        auto found = modelling.pictures.find(picture.key);
        if (found == modelling.pictures.end())
        {
            continue;
        }
        ModellingPanel::Picture& kept = found->second;
        kept.isLoading = false;
        kept.loadSeconds = picture.seconds;
        if (!picture.problem.empty())
        {
            kept.problem = picture.problem;
            continue;
        }
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture.width, picture.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     picture.pixels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);
        kept.texture = texture;
        kept.width = picture.width;
        kept.height = picture.height;
        // Its pixels and the smaller sizes under them, a third more.
        kept.bytes = (size_t)picture.width * (size_t)picture.height * 4 * 4 / 3;
    }

    // The ones asked for and not yet read, the latest drawn first, a few at
    // a time.
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    while (running < PictureLoadsAtOnce)
    {
        ModellingPanel::Picture* next = nullptr;
        std::string nextKey;
        for (auto& [key, picture] : modelling.pictures)
        {
            if (picture.isQueued && (next == nullptr || picture.lastDrawn > next->lastDrawn))
            {
                next = &picture;
                nextKey = key;
            }
        }
        if (next == nullptr)
        {
            break;
        }
        next->isQueued = false;
        next->isLoading = true;
        ++running;
        {
            std::lock_guard<std::mutex> guard(shared->lock);
            shared->running++;
        }
        std::string path = next->path;
        int crop = next->crop;
        int maxSide = next->maxSide;
        std::thread([shared, nextKey, path, crop, maxSide]()
        {
            LandedPicture picture = DecodePicture(nextKey, path, crop, maxSide);
            {
                std::lock_guard<std::mutex> guard(shared->lock);
                shared->landed.push_back(std::move(picture));
                shared->running--;
            }
            WindowService::WakeMainLoop();
        }).detach();
    }

    // Let go of what has not been drawn for a while: a step or an object
    // left, the panel shut.
    for (auto picture = modelling.pictures.begin(); picture != modelling.pictures.end();)
    {
        if (!picture->second.isLoading && now - picture->second.lastDrawn > PictureKeptFor)
        {
            if (picture->second.texture != 0)
            {
                GLuint texture = picture->second.texture;
                glDeleteTextures(1, &texture);
            }
            picture = modelling.pictures.erase(picture);
        }
        else
        {
            ++picture;
        }
    }
}

void EditorUIProjectScene::ReleaseModellingPictures()
{
    for (auto& [key, picture] : modelling.pictures)
    {
        if (picture.texture != 0)
        {
            GLuint texture = picture.texture;
            glDeleteTextures(1, &texture);
        }
    }
    modelling.pictures.clear();
}

void EditorUIProjectScene::LayOutModellingMarkdown(const std::string& text, float textX, float textWidth, float& y)
{
    using Line = ModellingPanel::Line;
    float labelScale = Theme::LabelScale;
    float smallScale = Theme::LabelScale * 0.85f;
    const float lineHeight = 17.0f;
    std::vector<Line>& lines = modelling.detailLines;
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;

    // **bold** and `code` are read as plain words: the font has one face.
    auto plain = [](std::string line)
    {
        for (const std::string marker : {"**", "`"})
        {
            size_t at = 0;
            while ((at = line.find(marker, at)) != std::string::npos)
            {
                line.erase(at, marker.size());
            }
        }
        return line;
    };
    auto add = [&](const std::string& words, float at, float room, float scale, glm::vec4 color, float height)
    {
        for (const std::string& piece : BendGUI::WrapText(words, std::max(room, 30.0f), scale))
        {
            Line laid;
            laid.text = piece;
            laid.x = at;
            laid.y = y;
            laid.height = height;
            laid.scale = scale;
            laid.color = color;
            lines.push_back(laid);
            y += height;
        }
    };
    auto fill = [&](float at, float top, float width, float height, glm::vec4 color, float radius)
    {
        Line laid;
        laid.kind = Line::Kind::Fill;
        laid.x = at;
        laid.y = top;
        laid.width = width;
        laid.height = height;
        laid.color = color;
        laid.radius = radius;
        lines.push_back(laid);
    };
    auto trimmed = [](const std::string& line)
    {
        size_t first = line.find_first_not_of(" \t\r");
        size_t last = line.find_last_not_of(" \t\r");
        return first == std::string::npos ? std::string() : line.substr(first, last - first + 1);
    };

    // Its blocks, apart where a line is blank; a code block's blank lines
    // are its own.
    std::vector<std::vector<std::string>> blocks;
    std::vector<std::string> block;
    bool inCode = false;
    std::stringstream reading(text);
    std::string read;
    while (std::getline(reading, read))
    {
        if (!read.empty() && read.back() == '\r')
        {
            read.pop_back();
        }
        if (trimmed(read).rfind("```", 0) == 0)
        {
            inCode = !inCode;
        }
        if (!inCode && trimmed(read).empty())
        {
            if (!block.empty())
            {
                blocks.push_back(block);
                block.clear();
            }
            continue;
        }
        block.push_back(read);
    }
    if (!block.empty())
    {
        blocks.push_back(block);
    }

    auto headingOf = [](const std::string& line, std::string& words)
    {
        int level = 0;
        while (level < (int)line.size() && line[level] == '#')
        {
            ++level;
        }
        if (level < 1 || level > 3 || level >= (int)line.size() || line[level] != ' ')
        {
            return 0;
        }
        words = line.substr(level + 1);
        return level;
    };
    auto isItem = [](const std::string& line)
    {
        size_t first = line.find_first_not_of(' ');
        return first != std::string::npos && first + 1 < line.size() && (line[first] == '-' || line[first] == '*') &&
               line[first + 1] == ' ';
    };

    for (size_t index = 0; index < blocks.size(); ++index)
    {
        const std::vector<std::string>& blockLines = blocks[index];
        std::string words;
        int level = headingOf(blockLines[0], words);
        if (level > 0)
        {
            y += level == 1 ? 6.0f : 4.0f;
            float scale = level == 1 ? labelScale * 1.3f : (level == 2 ? labelScale * 1.12f : labelScale);
            add(plain(words), textX, textWidth, scale, Theme::TextLightGray, lineHeight * (level == 1 ? 1.3f : 1.12f));
            std::string rest;
            for (size_t line = 1; line < blockLines.size(); ++line)
            {
                rest += (rest.empty() ? "" : " ") + trimmed(blockLines[line]);
            }
            if (!rest.empty())
            {
                add(plain(rest), textX, textWidth, smallScale, Theme::TextGray, lineHeight);
            }
            std::string nextWords;
            bool nextIsHeading = index + 1 >= blocks.size() || headingOf(blocks[index + 1][0], nextWords) > 0;
            if (level > 1 && nextIsHeading && rest.empty())
            {
                add("not written yet", textX, textWidth, smallScale, Theme::StatusWaiting, lineHeight);
            }
        }
        else if (std::all_of(blockLines.begin(), blockLines.end(), [&](const std::string& line)
                             { return isItem(line) || line.rfind("  ", 0) == 0; }))
        {
            // A list: its items, a line that goes on one carried into it.
            std::vector<std::string> items;
            for (const std::string& line : blockLines)
            {
                if (isItem(line))
                {
                    items.push_back(trimmed(line).substr(2));
                }
                else if (!items.empty())
                {
                    items.back() += " " + trimmed(line);
                }
            }
            for (const std::string& item : items)
            {
                fill(textX + 3.0f, y + lineHeight * 0.5f - 2.0f, 4.0f, 4.0f, Theme::TextGray, 2.0f);
                add(plain(item), textX + 12.0f, textWidth - 12.0f, smallScale, Theme::TextGray, lineHeight);
            }
        }
        else if (blockLines[0].rfind("|", 0) == 0)
        {
            // A table: its rows, a rule's row left out, its cells in columns
            // of one width, each cell wrapped in its own.
            std::vector<std::vector<std::string>> rows;
            size_t columns = 0;
            for (const std::string& line : blockLines)
            {
                std::string row = trimmed(line);
                if (row.find_first_not_of("|-: ") == std::string::npos)
                {
                    continue;
                }
                if (!row.empty() && row.front() == '|')
                {
                    row.erase(0, 1);
                }
                if (!row.empty() && row.back() == '|')
                {
                    row.pop_back();
                }
                std::vector<std::string> cells;
                std::stringstream cutting(row);
                std::string cell;
                while (std::getline(cutting, cell, '|'))
                {
                    cells.push_back(plain(trimmed(cell)));
                }
                columns = std::max(columns, cells.size());
                rows.push_back(cells);
            }
            if (columns == 0)
            {
                continue;
            }
            // Each column as wide as its longest cell asks, a long one held
            // to half the card and a short one given room for its heading.
            std::vector<float> wanted(columns, 0.0f);
            for (const std::vector<std::string>& cells : rows)
            {
                for (size_t column = 0; column < cells.size(); ++column)
                {
                    float width = BendGUI::GetTextWidth(cells[column], smallScale) + 10.0f;
                    wanted[column] = std::max(wanted[column], std::clamp(width, textWidth * 0.08f, textWidth * 0.5f));
                }
            }
            float wantedTotal = 0.0f;
            for (float width : wanted)
            {
                wantedTotal += width;
            }
            std::vector<float> columnX(columns + 1, textX);
            for (size_t column = 0; column < columns; ++column)
            {
                columnX[column + 1] = columnX[column] + textWidth * wanted[column] / std::max(wantedTotal, 1.0f);
            }
            for (size_t row = 0; row < rows.size(); ++row)
            {
                float rowTop = y;
                float rowBottom = y;
                for (size_t column = 0; column < rows[row].size(); ++column)
                {
                    y = rowTop;
                    add(rows[row][column], columnX[column], columnX[column + 1] - columnX[column] - 8.0f, smallScale,
                        row == 0 ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray), lineHeight);
                    rowBottom = std::max(rowBottom, y);
                }
                y = rowBottom + 2.0f;
                fill(textX, y - 1.0f, textWidth, 1.0f, row == 0 ? glm::vec4(Theme::Border) : glm::vec4(Theme::Border) * 0.6f, 0.0f);
            }
        }
        else if (trimmed(blockLines[0]).rfind("```", 0) == 0)
        {
            // Code: on a darker ground, its lines as they are.
            size_t first = lines.size();
            float top = y;
            y += 4.0f;
            for (const std::string& line : blockLines)
            {
                if (trimmed(line).rfind("```", 0) == 0)
                {
                    continue;
                }
                add(line, textX + 8.0f, textWidth - 16.0f, smallScale, Theme::TextGray, lineHeight);
            }
            y += 4.0f;
            Line ground;
            ground.kind = Line::Kind::Fill;
            ground.x = textX;
            ground.y = top;
            ground.width = textWidth;
            ground.height = y - top;
            ground.color = Theme::Button;
            ground.radius = Theme::RadiusButtonSmall;
            lines.insert(lines.begin() + (long)first, ground);
        }
        else
        {
            std::string paragraph;
            for (const std::string& line : blockLines)
            {
                paragraph += (paragraph.empty() ? "" : " ") + trimmed(line);
            }
            add(plain(paragraph), textX, textWidth, smallScale, Theme::TextGray, lineHeight);
        }
        y += 5.0f;
    }
}

void EditorUIProjectScene::LayOutModellingStepView(const nlohmann::json& step, float textX, float textWidth, float& y)
{
    using Line = ModellingPanel::Line;
    using Overlay = Line::Overlay;
    float smallScale = Theme::LabelScale * 0.85f;
    const float lineHeight = 17.0f;
    std::vector<Line>& lines = modelling.detailLines;
    const nlohmann::json& detail = modelling.detail;
    glm::vec4 dim = Theme::TextGray;
    dim.a *= 0.7f;
    std::string root = detail.contains("where") ? TextOf(detail["where"], "root") : "";
    std::string name = TextOf(detail, "name");
    std::string parent = TextOf(detail, "parent");
    std::string stepName = TextOf(step, "step");
    std::string condition = TextOf(step, "condition");
    bool isOwnDesign = detail.value("own_design", false);
    const nlohmann::json files = step.value("files", nlohmann::json::array());
    auto fileOf = [&](const std::string& key)
    {
        for (const nlohmann::json& file : files)
        {
            if (TextOf(file, "key") == key)
            {
                return file;
            }
        }
        return nlohmann::json();
    };
    auto exists = [](const nlohmann::json& file)
    {
        return file.is_object() && file.value("exists", true);
    };

    auto wrapped = [&](const std::string& text, float at, float room, glm::vec4 color)
    {
        for (const std::string& piece : BendGUI::WrapText(text, std::max(room, 30.0f), smallScale))
        {
            Line laid;
            laid.text = piece;
            laid.x = at;
            laid.y = y;
            laid.height = lineHeight;
            laid.scale = smallScale;
            laid.color = color;
            lines.push_back(laid);
            y += lineHeight;
        }
    };
    // A picture at x, this wide, its top at y; answers how tall it stands,
    // 0 when it cannot be read (said instead).
    auto picture = [&](const nlohmann::json& file, float at, float width, Overlay overlay,
                       const std::vector<Line::Cut>& cuts)
    {
        std::string relative = TextOf(file, "path");
        std::string version = file.contains("version") ? file["version"].dump() : "0";
        std::string path = root + "/" + relative;
        std::pair<int, int> size = ModellingPictureSize(path, version);
        if (size.first <= 0 || size.second <= 0)
        {
            wrapped("could not read " + relative, at, width, Theme::StatusDown);
            return 0.0f;
        }
        Line laid;
        laid.kind = Line::Kind::Picture;
        laid.x = at;
        laid.y = y;
        laid.width = width;
        laid.picturePath = path;
        laid.pictureRelative = relative;
        laid.pictureVersion = version;
        laid.pictureWidth = overlay == Overlay::Wipe ? std::max((size.first - ReviewGap) / 2, 1) : size.first;
        laid.pictureHeight = size.second;
        laid.height = std::round(width * (float)laid.pictureHeight / (float)laid.pictureWidth);
        laid.overlay = overlay;
        laid.cuts = cuts;
        lines.push_back(laid);
        return laid.height;
    };
    // A picture across the card, its caption and its path under it.
    auto figure = [&](const nlohmann::json& file, const std::string& caption, Overlay overlay = Overlay::None,
                      const std::vector<Line::Cut>& cuts = {})
    {
        if (!exists(file))
        {
            return false;
        }
        float height = picture(file, textX, textWidth, overlay, cuts);
        if (height <= 0.0f)
        {
            return false;
        }
        y += height + 4.0f;
        std::string path = TextOf(file, "path");
        wrapped(caption.empty() ? path : caption + " · " + path, textX, textWidth, dim);
        y += 8.0f;
        return true;
    };
    auto buttons = [&](const std::vector<std::pair<std::string, nlohmann::json>>& row)
    {
        float at = textX;
        float height = Theme::HeightButtonSmall;
        for (const auto& [label, action] : row)
        {
            float width = BendGUI::GetTextWidth(label, smallScale) + Theme::TextInset * 2.0f;
            if (at + width > textX + textWidth && at > textX)
            {
                at = textX;
                y += height + 4.0f;
            }
            Line laid;
            laid.kind = Line::Kind::Button;
            laid.text = label;
            laid.x = at;
            laid.y = y;
            laid.width = width;
            laid.height = height;
            laid.scale = smallScale;
            laid.action = action;
            lines.push_back(laid);
            at += width + 4.0f;
        }
        y += height + 6.0f;
    };
    // The grid wanted is the one of the sheet the object has now.
    auto wantGrid = [&]()
    {
        for (const nlohmann::json& other : detail.value("steps", nlohmann::json::array()))
        {
            for (const nlohmann::json& file : other.value("files", nlohmann::json::array()))
            {
                if (TextOf(file, "key") == "sheet_full" && file.value("exists", false))
                {
                    modelling.gridWanted = name + "|" + file["version"].dump();
                    return true;
                }
            }
        }
        return false;
    };

    size_t linesBefore = lines.size();
    y += 10.0f;
    const nlohmann::json passed = step.value("passed", nlohmann::json());
    bool isHistory = passed.is_object() && TextOf(passed, "by") == "history";
    bool isSetsOwn = !parent.empty() && !isOwnDesign && (stepName == "brief" || stepName == "ideas");
    if (isSetsOwn)
    {
        wrapped("The set's: a part's " + stepName + " is " + parent + "'s, shown here as it is there.", textX, textWidth,
                Theme::TextGray);
        y += 4.0f;
    }
    if (isHistory && (stepName == "brief" || stepName == "breakdown" || stepName == "ideas"))
    {
        wrapped("Designed before the pipeline had its design steps: its look came from the prop set's concept "
                "(props.md).",
                textX, textWidth, Theme::TextGray);
        y += 4.0f;
    }

    if (stepName == "brief" || stepName == "breakdown")
    {
        nlohmann::json file = fileOf(stepName);
        if (exists(file))
        {
            std::string relative = TextOf(file, "path");
            const std::string& text = ModellingFileText(root + "/" + relative,
                                                        file.contains("version") ? file["version"].dump() : "0");
            LayOutModellingMarkdown(text, textX, textWidth, y);
            wrapped(relative, textX, textWidth, dim);
        }
    }
    else if (stepName == "ideas")
    {
        // The ideas, two to a row, each named under it; the one picked says
        // so. Picking one is the user's press (M4 c).
        const nlohmann::json ideas = step.value("idea_files", nlohmann::json::array());
        if (ideas.empty() && !isHistory)
        {
            wrapped("No ideas drawn yet: Claude draws them from the brief (four at a time, about $0.034 each).", textX,
                    textWidth, Theme::TextGray);
        }
        float gap = 8.0f;
        float cellWidth = (textWidth - gap) * 0.5f;
        for (size_t index = 0; index < ideas.size(); index += 2)
        {
            float rowHeight = 0.0f;
            float top = y;
            for (size_t column = 0; column < 2 && index + column < ideas.size(); ++column)
            {
                const nlohmann::json& idea = ideas[index + column];
                y = top;
                float at = textX + (cellWidth + gap) * (float)column;
                float height = picture(idea, at, cellWidth, Overlay::None, {});
                y = top + height + 2.0f;
                std::string ideaName = TextOf(idea, "name");
                bool isPicked = TextOf(step, "choice") == ideaName && condition == "passed";
                if (!isPicked && !isSetsOwn && height > 0.0f)
                {
                    // The user's pick (M4 c): it passes the ideas on this one.
                    Line laid;
                    laid.kind = Line::Kind::Button;
                    laid.text = "Pick this";
                    laid.scale = smallScale;
                    laid.width = BendGUI::GetTextWidth(laid.text, smallScale) + Theme::TextInset * 2.0f;
                    laid.height = Theme::HeightButtonSmall;
                    laid.x = at + cellWidth - laid.width;
                    laid.y = y;
                    laid.action = {{"kind", "pick"}, {"choice", ideaName}, {"primary", true}};
                    lines.push_back(laid);
                }
                float nameTop = y;
                wrapped(ideaName + (isPicked ? " · picked" : ""), at, cellWidth,
                        isPicked ? glm::vec4(Theme::StatusConnected) : dim);
                y = std::max(y, nameTop + Theme::HeightButtonSmall + 2.0f);
                rowHeight = std::max(rowHeight, y - top);
            }
            y = top + rowHeight + gap;
        }
    }
    else if (stepName == "look" && !parent.empty())
    {
        // A part's look: its cut of the set's look, outlined there, then the
        // cut itself (or a picture of its own the user approved).
        const nlohmann::json setLook = detail.value("set_look", nlohmann::json());
        const nlohmann::json cut = detail.value("cut", nlohmann::json());
        if (cut.is_array() && cut.size() == 4 && exists(setLook))
        {
            Line::Cut outlined;
            outlined.name = name;
            outlined.box = glm::vec4(cut[0].get<float>(), cut[1].get<float>(), cut[2].get<float>(), cut[3].get<float>());
            outlined.isStrong = true;
            figure(setLook, "cut " + NumberText(cut[0]) + ", " + NumberText(cut[1]) + ", " + NumberText(cut[2]) + ", " +
                                NumberText(cut[3]) + " of " + parent + "'s look",
                   Overlay::Cuts, {outlined});
        }
        std::string source = TextOf(detail, "look_source");
        if (!source.empty())
        {
            wrapped("Its own picture, approved before it was a part: " + source, textX, textWidth, Theme::TextGray);
        }
        if (isOwnDesign)
        {
            wrapped("Designed on its own, then taken in as a part of " + parent + ".", textX, textWidth, Theme::TextGray);
        }
        figure(fileOf("look"), "the part's look");
    }
    else if (stepName == "look" || stepName == "split")
    {
        // A set's look: its parts' boxes over it. In the split (G88 a) a box
        // dragged over it makes a part, once the look is through.
        if (stepName == "split" && !parent.empty())
        {
            wrapped("A part is one model: " + parent + " was split into its parts.", textX, textWidth, Theme::TextGray);
        }
        std::vector<Line::Cut> cuts;
        for (const nlohmann::json& part : detail.value("part_rows", nlohmann::json::array()))
        {
            const nlohmann::json cut = part.value("cut", nlohmann::json());
            if (cut.is_array() && cut.size() == 4)
            {
                Line::Cut outlined;
                outlined.name = TextOf(part, "name");
                outlined.box =
                    glm::vec4(cut[0].get<float>(), cut[1].get<float>(), cut[2].get<float>(), cut[3].get<float>());
                cuts.push_back(outlined);
            }
        }
        size_t before = lines.size();
        bool isLookThrough = false;
        nlohmann::json look = nlohmann::json::object();
        for (const nlohmann::json& other : detail.value("steps", nlohmann::json::array()))
        {
            if (TextOf(other, "step") == "look")
            {
                look = other;
                isLookThrough = TextOf(other, "condition") == "passed";
            }
        }
        bool isCuttable = stepName == "split" && parent.empty() && isLookThrough;
        std::string under = cuts.empty() ? "" : "each part's box over the look it is cut from. ";
        if (isCuttable)
        {
            under += "Drag a box over it for a part of its own.";
        }
        else if (stepName == "look" && parent.empty() && isLookThrough)
        {
            under += "Parts are cut in the split, the next step.";
        }
        if (stepName == "split" && !isLookThrough)
        {
            wrapped("Its look is not through yet.", textX, textWidth, Theme::TextGray);
        }
        else if (stepName == "split")
        {
            // The look is the look step's file.
            nlohmann::json lookFile;
            for (const nlohmann::json& file : look.value("files", nlohmann::json::array()))
            {
                if (TextOf(file, "key") == "look")
                {
                    lookFile = file;
                }
            }
            figure(lookFile, under, Overlay::Cuts, cuts);
        }
        if (stepName == "look")
        {
            figure(fileOf("look"), under, Overlay::Cuts, cuts);
        }
        for (size_t index = before; index < lines.size() && isCuttable; ++index)
        {
            if (lines[index].kind == Line::Kind::Picture)
            {
                lines[index].action = {{"kind", "cut"}};
                break;
            }
        }
    }
    else if (stepName == "sheet")
    {
        nlohmann::json sheet = fileOf("sheet");
        if (exists(sheet))
        {
            bool hasGrid = wantGrid();
            std::vector<std::pair<std::string, nlohmann::json>> row;
            if (hasGrid)
            {
                row.push_back({"grid", {{"kind", "grid"}}});
            }
            row.push_back({"open", {{"kind", "picture"}, {"picture", TextOf(sheet, "path")}}});
            buttons(row);
            figure(sheet, hasGrid ? "centimetres from the overall sheet, as the measure reads them" : "",
                   hasGrid ? Overlay::Grid : Overlay::None);
        }
    }
    else if (stepName == "review")
    {
        nlohmann::json review = fileOf("review");
        if (exists(review))
        {
            bool hasGrid = wantGrid();
            std::vector<std::pair<std::string, nlohmann::json>> row;
            for (const char* mode : {"wipe", "blend", "sheet", "model"})
            {
                row.push_back({mode, {{"kind", "review"}, {"review", mode}}});
            }
            if (hasGrid)
            {
                row.push_back({"grid", {{"kind", "grid"}}});
            }
            row.push_back({"open", {{"kind", "picture"}, {"picture", TextOf(review, "path")}}});
            buttons(row);
            figure(review, "wipe: the sheet left of the line, the model right of it; drag it. blend: the model over the "
                           "sheet",
                   Overlay::Wipe);
        }
        figure(fileOf("review_close"), "each close-up beside the model from its camera");
    }
    else if (stepName == "measure")
    {
        figure(fileOf("measure_overlay"),
               "red: a band over the tolerance · yellow: a band accepted · magenta: the model's outline within it");
        // The measure's table: each view's mean, its worst band and the bands
        // over the tolerance, an accepted one amber (the browser app's measureTable).
        const nlohmann::json report = detail.value("measure", nlohmann::json());
        if (report.is_object() && report.contains("views"))
        {
            const nlohmann::json accepted = detail.value("accepted", nlohmann::json::array());
            double tolerance = report.value("tolerance_mm", 0.0);
            bool isSwapped = TextOf(report, "ends") == "swapped";
            float columns[4] = {textX, textX + textWidth * 0.2f, textX + textWidth * 0.38f, textX + textWidth * 0.58f};
            float lastWidth = textWidth * 0.42f;
            auto cell = [&](const std::string& text, int column, glm::vec4 color)
            {
                float room = column == 3 ? lastWidth : columns[column + 1] - columns[column] - 6.0f;
                std::vector<std::string> pieces = BendGUI::WrapText(text, std::max(room, 20.0f), smallScale);
                float top = y;
                for (const std::string& piece : pieces)
                {
                    Line laid;
                    laid.text = piece;
                    laid.x = columns[column];
                    laid.y = top;
                    laid.height = lineHeight;
                    laid.scale = smallScale;
                    laid.color = color;
                    lines.push_back(laid);
                    top += lineHeight;
                }
                return top;
            };
            y += 4.0f;
            float bottom = y;
            bottom = std::max(bottom, cell("view", 0, Theme::TextLightGray));
            bottom = std::max(bottom, cell("mean", 1, Theme::TextLightGray));
            bottom = std::max(bottom, cell("worst band", 2, Theme::TextLightGray));
            bottom = std::max(bottom, cell("bands over " + NumberText(report["tolerance_mm"]) + " mm", 3,
                                           Theme::TextLightGray));
            y = bottom + 2.0f;
            Line rule;
            rule.kind = Line::Kind::Fill;
            rule.x = textX;
            rule.y = y - 1.0f;
            rule.width = textWidth;
            rule.height = 1.0f;
            rule.color = Theme::Border;
            lines.push_back(rule);
            for (auto view = report["views"].begin(); view != report["views"].end(); ++view)
            {
                const nlohmann::json& numbers = view.value();
                const nlohmann::json bands = numbers.value("bands", nlohmann::json::array());
                double worst = 0.0;
                for (const nlohmann::json& band : bands)
                {
                    worst = std::max(worst, band.value("mean_mm", 0.0));
                }
                bool isEnd = view.key() == "left" || view.key() == "right";
                bottom = y;
                bottom = std::max(bottom, cell(view.key() + (isEnd && isSwapped ? " (swapped)" : ""), 0, Theme::TextGray));
                bottom = std::max(bottom, cell(NumberText(numbers.value("mean_mm", nlohmann::json(0))) + " mm", 1,
                                               Theme::TextLightGray));
                bottom = std::max(bottom, cell(NumberText(nlohmann::json(worst)) + " mm", 2, Theme::TextLightGray));
                float overTop = y;
                bool anyOver = false;
                for (const nlohmann::json& band : bands)
                {
                    double mean = band.value("mean_mm", 0.0);
                    if (mean <= tolerance)
                    {
                        continue;
                    }
                    anyOver = true;
                    double from = band.value("from", 0.0);
                    double to = band.value("to", 0.0);
                    bool isAccepted = false;
                    for (const nlohmann::json& entry : accepted)
                    {
                        isAccepted = isAccepted || (TextOf(entry, "view") == view.key() &&
                                                    entry.value("from", 0.0) - 1e-6 <= from && to <= entry.value("to", 0.0) + 1e-6);
                    }
                    char said[96];
                    std::snprintf(said, sizeof(said), "%.2f-%.2f m: %s mm%s", from, to,
                                  NumberText(band["mean_mm"]).c_str(), isAccepted ? " (accepted)" : "");
                    y = overTop;
                    overTop = cell(said, 3, isAccepted ? glm::vec4(Theme::StatusWaiting) : glm::vec4(Theme::StatusDown));
                }
                if (!anyOver)
                {
                    overTop = cell("none", 3, Theme::StatusConnected);
                }
                y = std::max(bottom, overTop) + 2.0f;
            }
            if (!accepted.empty())
            {
                y += 8.0f;
                wrapped("accepted disagreements", textX, textWidth, Theme::TextLightGray);
                for (const nlohmann::json& entry : accepted)
                {
                    wrapped(TextOf(entry, "view") + " " + NumberText(entry.value("from", nlohmann::json(0))) + "-" +
                                NumberText(entry.value("to", nlohmann::json(0))) + " m: " + TextOf(entry, "why"),
                            textX, textWidth, dim);
                }
            }
        }
    }
    else if (stepName == "build" || stepName == "optimize" || stepName == "bake" || stepName == "match" ||
             stepName == "place")
    {
        // Its model stands on the model stage at the card's top while the
        // step is shown (UpdateModellingView, M4 d, D8; project-flow.md M5 c),
        // turned by the stage's own camera; the place step puts it into the
        // game's scene by a press.
        nlohmann::json model = fileOf(stepName == "build"      ? "check_model"
                                      : stepName == "optimize" ? "optimize_model"
                                      : stepName == "bake"     ? "bake_model"
                                      : stepName == "match"    ? "match_model"
                                                               : "asset");
        if (stepName == "match" && !exists(model))
        {
            model = fileOf("bake_model");
        }
        if (stepName == "place" && !exists(model))
        {
            model = fileOf("optimize_model");
        }
        if (stepName == "place" && !exists(model))
        {
            model = fileOf("bake_model");
        }
        // A set is placed as its parts (the user, 2026-12-06), no model of
        // one piece: its parts' bakes stand where its assembly puts them.
        bool isSetsPlace = stepName == "place" && !detail.value("parent", nlohmann::json()).is_string() &&
                           !detail.value("part_rows", nlohmann::json::array()).empty();
        if (isSetsPlace)
        {
            wrapped("A set is finished as its parts, each its own model, standing where its assembly puts them: "
                    "no model of one piece.",
                    textX, textWidth, dim);
            if (!modelling.viewProblem.empty())
            {
                wrapped("They are not shown on the model stage: " + modelling.viewProblem, textX, textWidth,
                        Theme::StatusDown);
            }
            else
            {
                wrapped("They stand on the model stage above, a scene of their own and not the game's, never "
                        "saved: drag on it to turn them, scroll to come closer, or lay it over the map. The game "
                        "comes back when the workspace shuts.",
                        textX, textWidth, Theme::TextGray);
            }
        }
        else if (exists(model))
        {
            wrapped("The model: " + TextOf(model, "path") + ".", textX, textWidth, dim);
            if (!modelling.viewProblem.empty())
            {
                wrapped("It is not shown on the model stage: " + modelling.viewProblem, textX, textWidth,
                        Theme::StatusDown);
            }
            else
            {
                wrapped("It stands on the model stage above, a scene of its own and not the game's, never saved: "
                        "drag on it to turn it, scroll to come closer, or lay it over the map. The game comes back "
                        "when the workspace shuts.",
                        textX, textWidth, Theme::TextGray);
            }
        }
        if (stepName == "match")
        {
            // A set's part built to its set's joints (Sands' user,
            // 2026-12-21, modelling-pipeline.md D12): the model as drawn
            // beside it, for the user's word.
            figure(fileOf("match_review"), "the part as drawn on the left, built to its set's joints on the right");
        }
        if (stepName == "optimize")
        {
            // The last thing done to the model (Sands' user, 2026-12-18): the
            // full model it was cut from beside it, for the user's word.
            figure(fileOf("optimize_review"), "the full model on the left, the one cut to its budget for the game "
                                              "on the right");
        }
        if (stepName == "place")
        {
            // The model is finished here; putting it in the game's scene is
            // the AI session's (combined-modelling.md D64).
            y += 6.0f;
            wrapped("Approve finishes the model: it is the project's to use. Putting it in the game's scene is "
                    "the AI's, in the chat.",
                    textX, textWidth, Theme::TextGray);
        }
    }
    else
    {
        for (const nlohmann::json& file : files)
        {
            if (TextOf(file, "kind") == "image" && TextOf(file, "role") == "output" && TextOf(file, "key") != "sheet_full")
            {
                figure(file, "");
            }
        }
    }
    if (lines.size() == linesBefore)
    {
        wrapped("Nothing made for this step yet.", textX, textWidth, dim);
    }

    // A set's assembly (the browser app's): where each part sits, metres from the
    // set's foot (along, across, up) and its turn, on the steps built of it.
    const nlohmann::json partRows = detail.value("part_rows", nlohmann::json::array());
    if (!partRows.empty() && (stepName == "breakdown" || stepName == "build" || stepName == "measure" ||
                              stepName == "bake" || stepName == "review" || stepName == "place"))
    {
        y += 10.0f;
        wrapped("assembly", textX, textWidth, Theme::TextLightGray);
        wrapped("Where each part sits in the set, metres from its foot (along, across, up), and its turn about up. "
                "The set's build puts the parts' models there as one.",
                textX, textWidth, dim);
        const nlohmann::json assembly = detail.value("assembly", nlohmann::json::object());
        // Each column's text cut to its room, a part named without its set's
        // name before it (the step's card is narrower than the panel was, M5 a, M6 c).
        float columns[4] = {textX, textX + textWidth * 0.5f, textX + textWidth * 0.82f, textX + textWidth};
        std::string setPrefix = TextOf(detail, "name") + "_";
        auto row = [&](const std::string& part, const std::string& at, const std::string& turn, glm::vec4 color,
                       glm::vec4 atColor)
        {
            std::string shortPart = part.compare(0, setPrefix.size(), setPrefix) == 0 && part.size() > setPrefix.size()
                                        ? part.substr(setPrefix.size())
                                        : part;
            std::string texts[3] = {shortPart, at, turn};
            for (int column = 0; column < 3; ++column)
            {
                float room = columns[column + 1] - columns[column] - Theme::TextInset;
                if (BendGUI::GetTextWidth(texts[column], smallScale) > room)
                {
                    std::vector<std::string> cut =
                        BendGUI::WrapText(texts[column], std::max(room, 20.0f), smallScale, BendGUI::TextWrapMode::Ellipsis);
                    texts[column] = cut.empty() ? std::string() : cut.front();
                }
                Line laid;
                laid.text = texts[column];
                laid.x = columns[column];
                laid.y = y;
                laid.height = lineHeight;
                laid.scale = smallScale;
                laid.color = column == 1 ? atColor : color;
                lines.push_back(laid);
            }
            y += lineHeight;
        };
        y += 4.0f;
        row("part", "at (m)", "turn", Theme::TextLightGray, Theme::TextLightGray);
        for (const nlohmann::json& part : partRows)
        {
            std::string partName = TextOf(part, "name");
            nlohmann::json entry = assembly.contains(partName) ? assembly[partName] : nlohmann::json();
            std::vector<nlohmann::json> places;
            if (entry.is_array())
            {
                places = entry.get<std::vector<nlohmann::json>>();
            }
            else if (entry.is_object())
            {
                places.push_back(entry);
            }
            if (places.empty())
            {
                row(partName, "not placed", "", Theme::TextGray, Theme::StatusDown);
                continue;
            }
            for (size_t index = 0; index < places.size(); ++index)
            {
                const nlohmann::json at = places[index].value("at", nlohmann::json::array());
                std::string said;
                for (const nlohmann::json& value : at)
                {
                    said += (said.empty() ? "" : ", ") + NumberText(value);
                }
                // A turn of one number (about up) or three (about x, y and z), and a mirrored twin's word.
                const nlohmann::json turn = places[index].value("turn", nlohmann::json(0));
                std::string turned;
                for (const nlohmann::json& value : turn.is_array() ? turn : nlohmann::json::array({turn}))
                {
                    turned += (turned.empty() ? "" : ", ") + NumberText(value);
                }
                bool mirrored = places[index].contains("mirror") && !places[index]["mirror"].is_null() &&
                                places[index]["mirror"] != false;
                row(partName + (index > 0 ? " #" + std::to_string(index + 1) : ""), said,
                    turned + " deg" + (mirrored ? ", and mirrored" : ""), Theme::TextGray, Theme::TextLightGray);
            }
        }
        const nlohmann::json numbers = step.value("numbers", nlohmann::json::object());
        if (numbers.contains("parts") && numbers["parts"].is_object())
        {
            std::string said = "triangles:";
            for (auto part = numbers["parts"].begin(); part != numbers["parts"].end(); ++part)
            {
                said += " " + part.key() + " " + NumberText(part.value());
            }
            wrapped(said, textX, textWidth, dim);
        }
    }
}

void EditorUIProjectScene::DrawModellingPicture(const ModellingPanel::Line& laid, float x, float y, float width,
                                                float height, int maxSide)
{
    using Overlay = ModellingPanel::Line::Overlay;
    bool isWipe = laid.overlay == Overlay::Wipe;
    const ModellingPanel::Picture* first =
        ModellingPictureFor(laid.picturePath, laid.pictureVersion, isWipe ? ReviewSheet : Whole, maxSide);
    const ModellingPanel::Picture* second =
        isWipe ? ModellingPictureFor(laid.picturePath, laid.pictureVersion, ReviewModel, maxSide) : nullptr;
    bool isReady = first->texture != 0 && (!isWipe || second->texture != 0);
    if (!isReady)
    {
        // Its place held while it is read, or why it could not be.
        BendGUI::DrawPanel(x, y, width, height, Theme::Button, Theme::RadiusButtonSmall);
        std::string problem = !first->problem.empty() ? first->problem : (isWipe ? second->problem : "");
        float scale = Theme::LabelScale * 0.85f;
        std::string said = problem.empty() ? "reading the picture..." : problem;
        BendGUI::DrawText(said, x + Theme::TextInset, BendGUI::GetCenteredTextBaseline(y + std::min(height, 40.0f) * 0.5f, scale),
                          scale, problem.empty() ? glm::vec4(Theme::TextGray) : glm::vec4(Theme::StatusDown));
        return;
    }

    if (!isWipe)
    {
        BendGUI::DrawImage(first->texture, x, y, width, height);
    }
    else
    {
        // The sheet, then the model over it: past the line, faded in, or
        // alone.
        const std::string& mode = modelling.reviewMode;
        BendGUI::DrawImage(mode == "model" ? second->texture : first->texture, x, y, width, height);
        if (mode == "blend")
        {
            BendGUI::DrawImage(second->texture, x, y, width, height, glm::vec4(1.0f, 1.0f, 1.0f, modelling.wipeAt));
        }
        if (mode == "wipe")
        {
            float cut = std::round(width * modelling.wipeAt);
            BendGUI::BeginRoundedClip(x + cut, y, width - cut, height, BendGUI::Corner(0.0f));
            BendGUI::DrawImage(second->texture, x, y, width, height);
            if (modelling.hasCardClip)
            {
                BendGUI::BeginRoundedClip(modelling.cardClip.x, modelling.cardClip.y, modelling.cardClip.z,
                                          modelling.cardClip.w, modelling.cardClipRadius);
            }
            else
            {
                BendGUI::EndRoundedClip();
            }
            BendGUI::DrawPanel(x + cut - 1.0f, y, 2.0f, height, glm::vec4(0.75f, 0.22f, 0.17f, 1.0f));
        }
        // Pressed on it, the line (or the blend) follows the pointer while
        // the button is held.
        if (modelling.isLeftPressed && BendGUI::IsPointerOver(x, y, width, height))
        {
            modelling.isDraggingWipe = true;
        }
        if (modelling.isDraggingWipe && modelling.isLeftDown && BendGUI::IsPointerOver(x - 40.0f, y, width + 80.0f, height))
        {
            modelling.wipeAt = std::clamp(((float)uiSvc->currentMouseX - x) / std::max(width, 1.0f), 0.0f, 1.0f);
        }
    }

    // The sheet's grid, over the sheet or the review's left half (the model
    // laid out the same).
    if ((laid.overlay == Overlay::Grid || isWipe) && modelling.showsGrid && !modelling.gridWanted.empty() &&
        modelling.gridKey == modelling.gridWanted && modelling.grid.contains("size"))
    {
        float gridWidth = modelling.grid["size"][0].get<float>();
        if (gridWidth > 0.0f)
        {
            DrawSheetGrid(modelling.grid, x, y, width / gridWidth);
        }
    }

    // A box dragged over a set's look (M4 c): pressed on it, it follows the
    // pointer while the button is held; let go, a box of some size opens the
    // new part's form, and a click (no box) opens or shuts the picture over
    // the viewport, as any picture's click does.
    if (TextOf(laid.action, "kind") == "cut" && laid.pictureWidth > 0)
    {
        bool isOpenView = maxSide == OpenPictureSide;
        float toPixels = (float)laid.pictureWidth / std::max(width, 1.0f);
        glm::vec2 pointer((float)uiSvc->currentMouseX, (float)uiSvc->currentMouseY);
        glm::vec2 pixel(std::clamp((pointer.x - x) * toPixels, 0.0f, (float)laid.pictureWidth),
                        std::clamp((pointer.y - y) * toPixels, 0.0f, (float)laid.pictureHeight));
        if (modelling.isLeftPressed && BendGUI::IsPointerOver(x, y, width, height))
        {
            modelling.isDraggingCut = true;
            modelling.isCutInOpenPicture = isOpenView;
            modelling.cutPicture = laid.pictureRelative;
            modelling.cutStart = pixel;
            modelling.cutNow = pixel;
            modelling.cutStartPointer = pointer;
        }
        if (modelling.isDraggingCut && modelling.cutPicture == laid.pictureRelative &&
            modelling.isCutInOpenPicture == isOpenView)
        {
            if (modelling.isLeftDown)
            {
                modelling.cutNow = pixel;
            }
            else
            {
                modelling.isDraggingCut = false;
                glm::vec2 moved = glm::abs(pointer - modelling.cutStartPointer);
                if (moved.x >= 6.0f && moved.y >= 6.0f)
                {
                    modelling.form = ModellingPanel::Form::Part;
                    modelling.formSet = modelling.chosenObject;
                    modelling.formPicture = laid.pictureRelative;
                    modelling.formCut = glm::round(glm::vec4(std::min(modelling.cutStart.x, modelling.cutNow.x),
                                                             std::min(modelling.cutStart.y, modelling.cutNow.y),
                                                             std::max(modelling.cutStart.x, modelling.cutNow.x),
                                                             std::max(modelling.cutStart.y, modelling.cutNow.y)));
                    modelling.formName.clear();
                    modelling.formTitle.clear();
                    modelling.formLong.clear();
                    modelling.formDeep.clear();
                    modelling.formHigh.clear();
                    modelling.formBudget = "3000";
                    modelling.pressProblem.clear();
                    modelling.pressVersion++;
                    BendGUI::FocusInput(modelling.formName);
                }
                else if (!isOpenView)
                {
                    bool isOpen = modelling.hasOpenPicture && modelling.openPicture.pictureRelative == laid.pictureRelative;
                    Contexts::Get<CommandRegistry>()->Execute(
                        "show_modelling_panel", {{"picture", isOpen ? "" : laid.pictureRelative}}, "click");
                }
            }
        }
        // The box being dragged, or the one the form is for, amber.
        glm::vec4 box(0.0f);
        bool hasBox = false;
        if (modelling.isDraggingCut && modelling.cutPicture == laid.pictureRelative)
        {
            box = glm::vec4(glm::min(modelling.cutStart, modelling.cutNow), glm::max(modelling.cutStart, modelling.cutNow));
            hasBox = true;
        }
        else if (modelling.form == ModellingPanel::Form::Part && modelling.formPicture == laid.pictureRelative)
        {
            box = modelling.formCut;
            hasBox = true;
        }
        if (hasBox)
        {
            float scale = width / (float)laid.pictureWidth;
            glm::vec4 amber(0.79f, 0.54f, 0.07f, 1.0f);
            BendGUI::DrawPanel(x + box.x * scale, y + box.y * scale, (box.z - box.x) * scale, (box.w - box.y) * scale,
                               glm::vec4(0.0f), BendGUI::Corner(0.0f), 3.0f, amber);
            float labelScale = Theme::LabelScale * 0.8f;
            BendGUI::DrawPanel(x + box.x * scale, y + box.y * scale, BendGUI::GetTextWidth("new part", labelScale) + 8.0f,
                               16.0f, amber);
            BendGUI::DrawText("new part", x + box.x * scale + 4.0f,
                              BendGUI::GetCenteredTextBaseline(y + box.y * scale + 8.0f, labelScale), labelScale,
                              glm::vec4(1.0f));
        }
    }

    // A set's parts' boxes, each named; the part shown stronger.
    if (laid.overlay == Overlay::Cuts && laid.pictureWidth > 0)
    {
        float scale = width / (float)laid.pictureWidth;
        float labelScale = Theme::LabelScale * 0.8f;
        for (const ModellingPanel::Line::Cut& cut : laid.cuts)
        {
            glm::vec4 color = cut.isStrong ? glm::vec4(0.106f, 0.455f, 0.29f, 1.0f) : glm::vec4(0.0f, 0.35f, 0.78f, 0.85f);
            float boxX = x + cut.box.x * scale;
            float boxY = y + cut.box.y * scale;
            float boxWidth = (cut.box.z - cut.box.x) * scale;
            float boxHeight = (cut.box.w - cut.box.y) * scale;
            BendGUI::DrawPanel(boxX, boxY, boxWidth, boxHeight, glm::vec4(0.0f), BendGUI::Corner(0.0f),
                               cut.isStrong ? 3.0f : 2.0f, color);
            float labelWidth = BendGUI::GetTextWidth(cut.name, labelScale) + 8.0f;
            BendGUI::DrawPanel(boxX, boxY, labelWidth, 16.0f, color);
            BendGUI::DrawText(cut.name, boxX + 4.0f, BendGUI::GetCenteredTextBaseline(boxY + 8.0f, labelScale), labelScale,
                              glm::vec4(1.0f));
        }
    }
}

bool EditorUIProjectScene::DrawModellingThumb(const std::string& path, const std::string& version, bool isReviewModel,
                                              float x, float y, float width, float height)
{
    // Read at twice the box's long side, in three sizes so a box a little
    // wider or narrower reads the same one.
    float wanted = std::max(width, height) * 2.0f;
    int maxSide = wanted <= 128.0f ? 128 : (wanted <= 256.0f ? 256 : 512);
    const ModellingPanel::Picture* picture =
        ModellingPictureFor(path, version, isReviewModel ? ReviewModel : Whole, maxSide);
    glm::vec4 fill = Theme::SceneBackground;
    BendGUI::DrawPanel(x, y, width, height, fill, Theme::RadiusButtonSmall);
    if (picture->texture == 0 || picture->width <= 0 || picture->height <= 0)
    {
        return false;
    }
    float scale = std::min(width / (float)picture->width, height / (float)picture->height);
    float drawnWidth = std::round((float)picture->width * scale);
    float drawnHeight = std::round((float)picture->height * scale);
    BendGUI::DrawImage(picture->texture, std::round(x + (width - drawnWidth) * 0.5f),
                       std::round(y + (height - drawnHeight) * 0.5f), drawnWidth, drawnHeight);
    return true;
}

nlohmann::json EditorUIProjectScene::ModellingStepPicture(const nlohmann::json& step) const
{
    const nlohmann::json& detail = modelling.detail;
    std::string root = detail.contains("where") ? TextOf(detail["where"], "root") : "";
    std::string stepName = TextOf(step, "step");
    auto made = [&](const nlohmann::json& file, bool isReviewModel)
    {
        std::string relative = TextOf(file, "path");
        return nlohmann::json{{"path", root + "/" + relative},
                              {"relative", relative},
                              {"version", file.contains("version") ? file["version"].dump() : "0"},
                              {"review", isReviewModel}};
    };
    // The ideas: the one picked, else the first drawn.
    if (stepName == "ideas")
    {
        const nlohmann::json ideas = step.value("idea_files", nlohmann::json::array());
        for (const nlohmann::json& idea : ideas)
        {
            if (TextOf(idea, "name") == TextOf(step, "choice"))
            {
                return made(idea, false);
            }
        }
        if (!ideas.empty())
        {
            return made(ideas[0], false);
        }
    }
    // Each step's own picture, the first of its keys whose file is there:
    // the review's model half, which the sheet beside it is not.
    // The split's is the look it is decided on (G88 a).
    if (stepName == "split")
    {
        for (const nlohmann::json& other : detail.value("steps", nlohmann::json::array()))
        {
            if (TextOf(other, "step") == "look")
            {
                return ModellingStepPicture(other);
            }
        }
        return nlohmann::json();
    }
    static const std::map<std::string, std::vector<std::string>> keys = {
        {"ideas", {"ideas"}},
        {"look", {"look"}},
        {"sheet", {"sheet", "sheet_full"}},
        {"closeups", {"closeups"}},
        {"measure", {"measure_overlay"}},
        {"review", {"review", "review_close"}},
        {"match", {"match_review"}},
        {"optimize", {"optimize_review"}}};
    auto found = keys.find(stepName);
    if (found == keys.end())
    {
        return nlohmann::json();
    }
    const nlohmann::json files = step.value("files", nlohmann::json::array());
    for (const std::string& key : found->second)
    {
        for (const nlohmann::json& file : files)
        {
            if (TextOf(file, "key") == key && file.value("exists", false))
            {
                return made(file, key == "review");
            }
        }
    }
    return nlohmann::json();
}

void EditorUIProjectScene::DrawModellingButtonLine(const ModellingPanel::Line& laid, float x, float y,
                                                   bool isPointerOverCard)
{
    std::string kind = TextOf(laid.action, "kind");
    bool isOn = false;
    nlohmann::json args = nlohmann::json::object();
    if (kind == "grid")
    {
        isOn = modelling.showsGrid;
        args["grid"] = !modelling.showsGrid;
    }
    else if (kind == "review")
    {
        isOn = modelling.reviewMode == TextOf(laid.action, "review");
        args["review"] = TextOf(laid.action, "review");
    }
    else if (kind == "picture")
    {
        std::string picture = TextOf(laid.action, "picture");
        isOn = modelling.hasOpenPicture && modelling.openPicture.pictureRelative == picture;
        args["picture"] = isOn ? "" : picture;
    }
    else if (kind == "close")
    {
        args["picture"] = "";
    }
    // The user's presses (M4 c): a primary one (Approve, Pick this, Make it)
    // outlined; while a press on the object is answered its buttons rest,
    // and Run says how long it has run.
    // The log's fold (M6 c) is the card's own, never resting.
    bool isPress = kind == "run" || kind == "approve" || kind == "pick" || kind == "split" || kind == "note" ||
                   kind == "make" || kind == "make_part" || kind == "cancel" || kind == "log";
    bool isPrimary = laid.action.is_object() && laid.action.value("primary", false);
    bool isResting = false;
    std::string label = laid.text;
    if (isPress && kind != "cancel" && kind != "log")
    {
        std::string object = modelling.chosenObject;
        if (kind == "make" || kind == "make_part")
        {
            object = modelling.formName;
            object.erase(0, std::min(object.find_first_not_of(' '), object.size()));
            object.erase(object.find_last_not_of(' ') + 1);
        }
        isResting = !object.empty() && IsModellingObjectBusy(object);
        if (kind == "run")
        {
            for (const ModellingPanel::Press& press : modelling.presses)
            {
                if (press.object == modelling.chosenObject && press.kind == "run" &&
                    press.step == TextOf(laid.action, "step") && !press.reply.IsDone())
                {
                    char said[64];
                    std::snprintf(said, sizeof(said), "running... %.0f s",
                                  std::chrono::duration<double>(std::chrono::steady_clock::now() - press.started).count());
                    label = said;
                }
            }
        }
    }
    // On, it is outlined as the step shown is.
    bool isOutlined = isOn || isPrimary;
    glm::vec4 background = isOn ? Theme::ButtonHover : Theme::Button;
    float width = std::max(laid.width, BendGUI::GetTextWidth(label, laid.scale > 0.0f ? laid.scale : Theme::LabelScale * 0.85f) +
                                           Theme::TextInset * 2.0f);
    float buttonX = x;
    if (BendGUI::DrawButton(buttonX, y, width, laid.height, background, isResting ? background : Theme::ButtonHover,
                            Theme::RadiusButtonSmall, isOutlined ? Theme::StrokeRegular : 0.0f, Theme::Selection) &&
        isPointerOverCard && !isResting)
    {
        if (isPress)
        {
            PressModelling(laid.action);
        }
        else
        {
            Contexts::Get<CommandRegistry>()->Execute("show_modelling_panel", args, "click");
        }
    }
    float scale = laid.scale > 0.0f ? laid.scale : Theme::LabelScale * 0.85f;
    glm::vec4 color = (isOn || isPrimary) ? Theme::TextLightGray : Theme::TextGray;
    if (isResting)
    {
        color.a *= 0.5f;
    }
    BendGUI::DrawText(label, buttonX + Theme::TextInset, BendGUI::GetCenteredTextBaseline(y + laid.height * 0.5f, scale),
                      scale, color);
}

void EditorUIProjectScene::DrawModellingInputLine(const ModellingPanel::Line& laid, float x, float y)
{
    std::string& buffer = ModellingField(TextOf(laid.action, "field"));
    float scale = laid.scale > 0.0f ? laid.scale : Theme::LabelScale * 0.85f;
    bool isSubmitted = BendGUI::DrawInput(x, y, laid.width, laid.height, buffer, Theme::Button, Theme::TextLightGray,
                                          Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border, laid.text, scale);
    // Enter presses what the field is for: Approve with the words, Fix with
    // the note; a form's fields, Make.
    if (isSubmitted)
    {
        nlohmann::json submit = laid.action.value("submit", nlohmann::json());
        if (modelling.form == ModellingPanel::Form::Object)
        {
            submit = {{"kind", "make"}};
        }
        else if (modelling.form == ModellingPanel::Form::Part)
        {
            submit = {{"kind", "make_part"}};
        }
        if (submit.is_object())
        {
            PressModelling(submit);
        }
    }
}

void EditorUIProjectScene::DrawModellingOpenPicture(float left, float top, float right, float bottom)
{
    using Line = ModellingPanel::Line;
    if (!modelling.hasOpenPicture || right - left < 120.0f || bottom - top < 120.0f)
    {
        return;
    }
    const Line& open = modelling.openPicture;
    float inset = Theme::CardPadding();
    BendGUI::DrawPanel(left, top, right - left, bottom - top, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular,
                       Theme::Border);
    sidePanelCards.push_back({left, top, right - left, bottom - top});
    bool isPointerOver = BendGUI::IsPointerOver(left, top, right - left, bottom - top);

    // Its heading: the file, and its buttons at the right.
    float smallScale = Theme::LabelScale * 0.85f;
    float rowHeight = Theme::HeightButtonSmall;
    float rowY = top + inset;
    std::vector<std::pair<std::string, nlohmann::json>> row;
    if (open.overlay == Line::Overlay::Wipe)
    {
        for (const char* mode : {"wipe", "blend", "sheet", "model"})
        {
            row.push_back({mode, {{"kind", "review"}, {"review", mode}}});
        }
    }
    if ((open.overlay == Line::Overlay::Wipe || open.overlay == Line::Overlay::Grid) && !modelling.gridWanted.empty())
    {
        row.push_back({"grid", {{"kind", "grid"}}});
    }
    row.push_back({"close", {{"kind", "close"}}});
    float buttonX = right - inset;
    for (auto button = row.rbegin(); button != row.rend(); ++button)
    {
        Line laid;
        laid.kind = Line::Kind::Button;
        laid.text = button->first;
        laid.action = button->second;
        laid.scale = smallScale;
        laid.width = BendGUI::GetTextWidth(laid.text, smallScale) + Theme::TextInset * 2.0f;
        laid.height = rowHeight;
        buttonX -= laid.width;
        DrawModellingButtonLine(laid, buttonX, rowY, isPointerOver);
        buttonX -= 4.0f;
    }
    std::vector<std::string> heading = BendGUI::WrapText(modelling.chosenObject + " - " + open.pictureRelative,
                                                         std::max(buttonX - left - inset * 2.0f, 40.0f), smallScale,
                                                         BendGUI::TextWrapMode::Ellipsis);
    if (!heading.empty())
    {
        BendGUI::DrawText(heading[0], left + inset + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, smallScale), smallScale,
                          Theme::TextLightGray);
    }

    // The picture as large as the room lets it stand, read at more pixels
    // than the card's.
    float roomX = left + inset;
    float roomY = rowY + rowHeight + inset;
    float roomWidth = right - left - inset * 2.0f;
    float roomHeight = bottom - inset - roomY;
    if (roomWidth <= 0.0f || roomHeight <= 0.0f || open.pictureWidth <= 0 || open.pictureHeight <= 0)
    {
        return;
    }
    float fit = std::min(roomWidth / (float)open.pictureWidth, roomHeight / (float)open.pictureHeight);
    float width = std::floor((float)open.pictureWidth * fit);
    float height = std::floor((float)open.pictureHeight * fit);
    modelling.hasCardClip = false;
    DrawModellingPicture(open, roomX + (roomWidth - width) * 0.5f, roomY + (roomHeight - height) * 0.5f, width, height,
                         OpenPictureSide);
}

nlohmann::json EditorUIProjectScene::ModellingPicturesState() const
{
    nlohmann::json textures = nlohmann::json::array();
    size_t bytes = 0;
    int loading = 0;
    std::string root = modelling.detail.is_object() && modelling.detail.contains("where")
                           ? TextOf(modelling.detail["where"], "root")
                           : "";
    for (const auto& [key, picture] : modelling.pictures)
    {
        bytes += picture.bytes;
        loading += (picture.isLoading || picture.isQueued) ? 1 : 0;
        std::string file = picture.path;
        if (!root.empty() && file.rfind(root + "/", 0) == 0)
        {
            file = file.substr(root.size() + 1);
        }
        textures.push_back({{"file", file},
                            {"crop", picture.crop == Whole ? "whole" : (picture.crop == ReviewSheet ? "sheet" : "model")},
                            {"maxSide", picture.maxSide},
                            {"width", picture.width},
                            {"height", picture.height},
                            {"megabytes", (double)picture.bytes / (1024.0 * 1024.0)},
                            {"loadSeconds", picture.loadSeconds},
                            {"state", picture.texture != 0 ? "read" : (!picture.problem.empty() ? "failed" : "reading")},
                            {"problem", picture.problem}});
    }
    size_t laidPictures = 0;
    size_t laidButtons = 0;
    for (const ModellingPanel::Line& laid : modelling.detailLines)
    {
        laidPictures += laid.kind == ModellingPanel::Line::Kind::Picture ? 1 : 0;
        laidButtons += laid.kind == ModellingPanel::Line::Kind::Button ? 1 : 0;
    }
    return {{"textures", textures},
            {"count", modelling.pictures.size()},
            {"reading", loading},
            {"megabytes", (double)bytes / (1024.0 * 1024.0)},
            {"laidPictures", laidPictures},
            {"laidButtons", laidButtons},
            {"open", modelling.hasOpenPicture ? modelling.openPicture.pictureRelative : ""},
            {"showsGrid", modelling.showsGrid},
            {"review", {{"mode", modelling.reviewMode}, {"wipeAt", modelling.wipeAt}}},
            {"grid", {{"wanted", modelling.gridWanted},
                      {"read", !modelling.gridWanted.empty() && modelling.gridKey == modelling.gridWanted},
                      {"views", modelling.grid.is_object() && modelling.grid.contains("views") ? modelling.grid["views"].size() : 0},
                      {"problem", modelling.gridProblem}}}};
}
