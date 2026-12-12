#include "Contexts/Editor/Tabs/TabLink.h"

#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace
{
    // How many times a half is read again before it is given up for this
    // frame: its writer writes for well under a microsecond.
    constexpr int kReadAttempts = 64;
}

TabLink::~TabLink()
{
    Close();
}

std::string TabLink::NameFor(long processId, const std::string& token)
{
#ifdef _WIN32
    return "Local\\GhostTabLink-" + std::to_string(processId) + "-" + token;
#else
    // A POSIX name is short: 31 characters on macOS.
    return "/ghosttab-" + std::to_string(processId) + "-" + token.substr(0, 8);
#endif
}

#ifdef _WIN32
bool TabLink::Create(const std::string& name)
{
    Close();
    HANDLE handle = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                       static_cast<DWORD>(sizeof(TabLinkBlock)), name.c_str());
    if (handle == nullptr)
    {
        return false;
    }
    void* view = MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(TabLinkBlock));
    if (view == nullptr)
    {
        CloseHandle(handle);
        return false;
    }
    mapping = handle;
    block = static_cast<TabLinkBlock*>(view);
    std::memset(static_cast<void*>(block), 0, sizeof(TabLinkBlock));
    block->latest = -1;
    block->version = TabLinkBlock::kVersion;
    block->magic = TabLinkBlock::kMagic;
    mappedName = name;
    isOwner = true;
    return true;
}

bool TabLink::Open(const std::string& name)
{
    Close();
    HANDLE handle = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
    if (handle == nullptr)
    {
        return false;
    }
    void* view = MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(TabLinkBlock));
    if (view == nullptr)
    {
        CloseHandle(handle);
        return false;
    }
    TabLinkBlock* opened = static_cast<TabLinkBlock*>(view);
    if (opened->magic != TabLinkBlock::kMagic || opened->version != TabLinkBlock::kVersion)
    {
        UnmapViewOfFile(view);
        CloseHandle(handle);
        return false;
    }
    mapping = handle;
    block = opened;
    mappedName = name;
    isOwner = false;
    return true;
}

void TabLink::Close()
{
    if (block != nullptr)
    {
        UnmapViewOfFile(block);
        block = nullptr;
    }
    if (mapping != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(mapping));
        mapping = nullptr;
    }
    mappedName.clear();
    isOwner = false;
}
#else
bool TabLink::Create(const std::string& name)
{
    Close();
    shm_unlink(name.c_str());
    int descriptor = shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, S_IRUSR | S_IWUSR);
    if (descriptor < 0)
    {
        return false;
    }
    if (ftruncate(descriptor, static_cast<off_t>(sizeof(TabLinkBlock))) != 0)
    {
        close(descriptor);
        shm_unlink(name.c_str());
        return false;
    }
    void* view = mmap(nullptr, sizeof(TabLinkBlock), PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
    close(descriptor);
    if (view == MAP_FAILED)
    {
        shm_unlink(name.c_str());
        return false;
    }
    block = static_cast<TabLinkBlock*>(view);
    std::memset(static_cast<void*>(block), 0, sizeof(TabLinkBlock));
    block->latest = -1;
    block->version = TabLinkBlock::kVersion;
    block->magic = TabLinkBlock::kMagic;
    mappedName = name;
    isOwner = true;
    return true;
}

bool TabLink::Open(const std::string& name)
{
    Close();
    int descriptor = shm_open(name.c_str(), O_RDWR, 0);
    if (descriptor < 0)
    {
        return false;
    }
    void* view = mmap(nullptr, sizeof(TabLinkBlock), PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
    close(descriptor);
    if (view == MAP_FAILED)
    {
        return false;
    }
    TabLinkBlock* opened = static_cast<TabLinkBlock*>(view);
    if (opened->magic != TabLinkBlock::kMagic || opened->version != TabLinkBlock::kVersion)
    {
        munmap(view, sizeof(TabLinkBlock));
        return false;
    }
    block = opened;
    mappedName = name;
    isOwner = false;
    return true;
}

void TabLink::Close()
{
    if (block != nullptr)
    {
        munmap(static_cast<void*>(block), sizeof(TabLinkBlock));
        block = nullptr;
    }
    if (isOwner && !mappedName.empty())
    {
        shm_unlink(mappedName.c_str());
    }
    mappedName.clear();
    isOwner = false;
}
#endif

void TabLink::WriteWindow(const TabWindowState& state)
{
    if (block == nullptr)
    {
        return;
    }
    block->windowSequence.fetch_add(1, std::memory_order_acq_rel);
    block->pointWidth = state.pointWidth;
    block->pointHeight = state.pointHeight;
    block->pixelWidth = state.pixelWidth;
    block->pixelHeight = state.pixelHeight;
    block->contentScale = state.contentScale;
    block->isFront = state.isFront ? 1 : 0;
    block->isFocused = state.isFocused ? 1 : 0;
    block->isMinimized = state.isMinimized ? 1 : 0;
    block->buttons = state.buttons;
    block->pointerX = state.pointerX;
    block->pointerY = state.pointerY;
    block->shellHeartbeat = state.shellHeartbeat;
    block->windowSequence.fetch_add(1, std::memory_order_acq_rel);
}

bool TabLink::ReadWindow(TabWindowState& outState) const
{
    if (block == nullptr)
    {
        return false;
    }
    for (int attempt = 0; attempt < kReadAttempts; attempt++)
    {
        uint32_t before = block->windowSequence.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
        {
            continue;
        }
        TabWindowState read;
        read.pointWidth = block->pointWidth;
        read.pointHeight = block->pointHeight;
        read.pixelWidth = block->pixelWidth;
        read.pixelHeight = block->pixelHeight;
        read.contentScale = block->contentScale;
        read.isFront = block->isFront != 0;
        read.isFocused = block->isFocused != 0;
        read.isMinimized = block->isMinimized != 0;
        read.buttons = block->buttons;
        read.pointerX = block->pointerX;
        read.pointerY = block->pointerY;
        read.shellHeartbeat = block->shellHeartbeat;
        if (block->windowSequence.load(std::memory_order_acquire) == before)
        {
            // Never written: the shell has not found this tab yet.
            if (before == 0)
            {
                return false;
            }
            outState = read;
            return true;
        }
    }
    return false;
}

bool TabLink::PushEvent(const TabLinkBlock::Event& event)
{
    if (block == nullptr)
    {
        return false;
    }
    uint32_t written = block->eventsWritten.load(std::memory_order_relaxed);
    uint32_t read = block->eventsRead.load(std::memory_order_acquire);
    if (written - read >= TabLinkBlock::kEventCapacity)
    {
        return false;
    }
    block->events[written % TabLinkBlock::kEventCapacity] = event;
    block->eventsWritten.store(written + 1, std::memory_order_release);
    return true;
}

bool TabLink::PeekEvent(TabLinkBlock::Event& outEvent) const
{
    if (block == nullptr)
    {
        return false;
    }
    uint32_t read = block->eventsRead.load(std::memory_order_relaxed);
    uint32_t written = block->eventsWritten.load(std::memory_order_acquire);
    if (read == written)
    {
        return false;
    }
    outEvent = block->events[read % TabLinkBlock::kEventCapacity];
    return true;
}

void TabLink::AdvanceEvent()
{
    if (block == nullptr)
    {
        return;
    }
    uint32_t read = block->eventsRead.load(std::memory_order_relaxed);
    if (read != block->eventsWritten.load(std::memory_order_acquire))
    {
        block->eventsRead.store(read + 1, std::memory_order_release);
    }
}

bool TabLink::PopEvent(TabLinkBlock::Event& outEvent)
{
    if (!PeekEvent(outEvent))
    {
        return false;
    }
    AdvanceEvent();
    return true;
}

void TabLink::WriteFrame(const TabFrameState& state)
{
    if (block == nullptr)
    {
        return;
    }
    block->frameSequence.fetch_add(1, std::memory_order_acq_rel);
    block->generation = state.generation;
    block->frameWidth = state.width;
    block->frameHeight = state.height;
    block->latest = state.latest;
    block->frameCounter = state.frameCounter;
    for (int index = 0; index < TabLinkBlock::kTextureCount; index++)
    {
        block->textureHandles[index] = state.textureHandles[index];
    }
    block->frameSequence.fetch_add(1, std::memory_order_acq_rel);
}

bool TabLink::ReadFrame(TabFrameState& outState) const
{
    if (block == nullptr)
    {
        return false;
    }
    for (int attempt = 0; attempt < kReadAttempts; attempt++)
    {
        uint32_t before = block->frameSequence.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
        {
            continue;
        }
        TabFrameState read;
        read.generation = block->generation;
        read.width = block->frameWidth;
        read.height = block->frameHeight;
        read.latest = block->latest;
        read.frameCounter = block->frameCounter;
        for (int index = 0; index < TabLinkBlock::kTextureCount; index++)
        {
            read.textureHandles[index] = block->textureHandles[index];
        }
        if (block->frameSequence.load(std::memory_order_acquire) == before)
        {
            outState = read;
            return before != 0;
        }
    }
    return false;
}

int TabLink::CursorShape() const
{
    return block != nullptr ? block->cursorShape.load(std::memory_order_relaxed) : 0;
}

bool TabLink::WantsPointerCapture() const
{
    return block != nullptr && block->wantsPointerCapture.load(std::memory_order_relaxed) != 0;
}

void TabLink::AskCursorShape(int shape)
{
    if (block != nullptr)
    {
        block->cursorShape.store(shape, std::memory_order_relaxed);
    }
}

void TabLink::AskPointerCapture(bool isCaptured)
{
    if (block != nullptr)
    {
        block->wantsPointerCapture.store(isCaptured ? 1 : 0, std::memory_order_relaxed);
    }
}

void TabLink::SetWakeWindow(void* systemWindowHandle)
{
    if (block == nullptr)
    {
        return;
    }
    int64_t handle = static_cast<int64_t>(reinterpret_cast<intptr_t>(systemWindowHandle));
    // The tab made the block; the shell opened it.
    if (isOwner)
    {
        block->tabWakeWindow.store(handle, std::memory_order_release);
    }
    else
    {
        block->shellWakeWindow.store(handle, std::memory_order_release);
    }
}

void TabLink::WakeOtherSide() const
{
    if (block == nullptr)
    {
        return;
    }
    int64_t handle = isOwner ? block->shellWakeWindow.load(std::memory_order_acquire)
                             : block->tabWakeWindow.load(std::memory_order_acquire);
    if (handle == 0)
    {
        return;
    }
#ifdef _WIN32
    // What glfwPostEmptyEvent posts to its own thread: a message that does
    // nothing but end the other loop's wait for one.
    PostMessageW(reinterpret_cast<HWND>(static_cast<intptr_t>(handle)), WM_NULL, 0, 0);
#endif
}
