#include "Infrastructure/StoreRooms.h"

namespace
{
    StoreRooms::Platform* g_platform = nullptr;
}

void StoreRooms::SetPlatform(Platform* platform)
{
    g_platform = platform;
}

bool StoreRooms::IsThere()
{
    return g_platform != nullptr;
}

std::string StoreRooms::OwnName()
{
    return (g_platform != nullptr) ? g_platform->OwnName() : std::string();
}

std::string StoreRooms::NameOf(int peer)
{
    return (g_platform != nullptr) ? g_platform->NameOf(peer) : std::string();
}

void StoreRooms::Host(int mostFriends)
{
    if (g_platform != nullptr)
    {
        g_platform->Host(mostFriends);
    }
}

StoreRooms::Hosting StoreRooms::HostingState()
{
    return (g_platform != nullptr) ? g_platform->HostingState() : Hosting::None;
}

bool StoreRooms::AskFriendsIn()
{
    return g_platform != nullptr && g_platform->AskFriendsIn();
}

std::uint64_t StoreRooms::TakeAskedInto()
{
    return (g_platform != nullptr) ? g_platform->TakeAskedInto() : 0;
}

void StoreRooms::Join(std::uint64_t room)
{
    if (g_platform != nullptr)
    {
        g_platform->Join(room);
    }
}

void StoreRooms::Leave()
{
    if (g_platform != nullptr)
    {
        g_platform->Leave();
    }
}

void StoreRooms::Send(int peer, const std::string& bytes)
{
    if (g_platform != nullptr)
    {
        g_platform->Send(peer, bytes);
    }
}

void StoreRooms::SendLoose(int peer, const std::string& bytes)
{
    if (g_platform != nullptr && bytes.size() <= MostLooseBytes)
    {
        g_platform->SendLoose(peer, bytes);
    }
}

void StoreRooms::Drop(int peer)
{
    if (g_platform != nullptr)
    {
        g_platform->Drop(peer);
    }
}

int StoreRooms::PeerCount()
{
    return (g_platform != nullptr) ? g_platform->PeerCount() : 0;
}

void StoreRooms::Poll(std::vector<Event>& outEvents)
{
    if (g_platform != nullptr)
    {
        g_platform->Poll(outEvents);
    }
}
