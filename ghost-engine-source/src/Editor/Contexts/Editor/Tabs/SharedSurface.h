#pragma once

#include <string>

// THE TEXTURES A TAB AND THE SHELL SHARE (.claude/plans/editor-tabs-shell.md,
// D6): a chain of three, so the one the shell is reading is never the one the
// tab is drawing. On Windows they are Direct3D 11 textures made shared, which
// each process's OpenGL reaches through WGL_NV_DX_interop2: the tab copies
// its finished frame into the next one, and the shell opens the three by
// their handles and draws the latest. The spike measured it between
// processes (editor-tabs-shell-spike.cpp, S1). On a Mac it will be an
// IOSurface a texture (M8); until then nothing there shares.
//
// Main thread only, with the OpenGL context current, like every GL call.
namespace SharedSurface
{
    constexpr int kTextureCount = 3;

    // Whether this machine can share textures between processes, tried once
    // with a real texture, since the extension can be offered and still fail
    // (Spout's finding on some Intel and two-GPU machines). False with why.
    bool IsAvailable(std::string& outReason);

    // The tab's end of a chain.
    class Producer
    {
    public:
        Producer() = default;
        ~Producer();
        Producer(const Producer&) = delete;
        Producer& operator=(const Producer&) = delete;

        // Makes the chain anew at this size, in pixels. The textures it had
        // are let go; the shell keeps its own hold on them until it has
        // opened the new ones.
        bool Resize(int width, int height, std::string& outError);
        // Copies the colour of `sourceFramebuffer`, which is the chain's
        // size, into the next texture and hands it to the GPU. Answers which
        // texture now holds the latest frame, -1 when there is no chain.
        int Publish(unsigned int sourceFramebuffer);
        void Release();

        int Width() const { return width; }
        int Height() const { return height; }
        // Counts the chains made: the shell opens the textures again when it
        // changes.
        int Generation() const { return generation; }
        long long Handle(int index) const;

    private:
        struct Texture
        {
            void* texture = nullptr;
            void* sharedHandle = nullptr;
            void* interopObject = nullptr;
            unsigned int glTexture = 0;
            unsigned int framebuffer = 0;
        };
        Texture textures[kTextureCount];
        int width = 0;
        int height = 0;
        int generation = 0;
        int latest = -1;
    };

    // The shell's end of one tab's chain.
    class Consumer
    {
    public:
        Consumer() = default;
        ~Consumer();
        Consumer(const Consumer&) = delete;
        Consumer& operator=(const Consumer&) = delete;

        // Opens a chain by its handles. What was open before is let go only
        // once the new one is open, so a picture stays to draw meanwhile.
        bool Open(const long long handles[kTextureCount], int chainWidth, int chainHeight);
        bool IsOpen() const { return isOpen; }
        // Copies a rectangle of texture `index`, a texel a pixel, into the
        // framebuffer bound for drawing: both corners in pixels from the
        // bottom-left.
        void Draw(int index, int sourceX, int sourceY, int drawWidth, int drawHeight, int targetX, int targetY) const;
        void Release();

        int Width() const { return width; }
        int Height() const { return height; }

    private:
        struct Texture
        {
            void* texture = nullptr;
            void* interopObject = nullptr;
            unsigned int glTexture = 0;
            unsigned int framebuffer = 0;
        };
        Texture textures[kTextureCount];
        int width = 0;
        int height = 0;
        bool isOpen = false;
    };
}
