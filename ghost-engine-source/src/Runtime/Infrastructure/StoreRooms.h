#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// A room a game opens to its player's friends on the store it was bought from.
// The store knows who they are, asks them in, and carries what the machines in
// the room say to one another wherever each of them is, so nobody types an
// address or opens a port. A game asks for it here and knows no store; the
// player's own platform does it (SteamRooms). With none, the editor's Play and
// a player outside a store, IsThere is false and nothing is opened.
//
// One room at a time, hosted or joined. A message is whole, and arrives once
// and in the order it was sent, but for one sent loosely. Nothing here waits: what is asked for happens
// over the next frames, and Poll says how it went. Main thread only.
namespace StoreRooms
{
    struct Event
    {
        enum class Kind
        {
            // A friend's machine is on the line; for who joined, the host's.
            Joined,
            // It is off it, or never came on: `bytes` says why, for the log.
            Left,
            Message
        };
        Kind kind = Kind::Message;
        int peer = 0;
        std::string bytes;
    };

    // How far the room this machine hosts has come: the store is asked for it
    // and answers a moment later, or not.
    enum class Hosting
    {
        None,
        Opening,
        Open,
        Failed
    };

    // What a store does of it, each function its namespace's own.
    class Platform
    {
    public:
        virtual ~Platform() = default;
        virtual std::string OwnName() = 0;
        virtual std::string NameOf(int peer) = 0;
        virtual void Host(int mostFriends) = 0;
        virtual Hosting HostingState() = 0;
        virtual bool AskFriendsIn() = 0;
        virtual std::uint64_t TakeAskedInto() = 0;
        virtual void Join(std::uint64_t room) = 0;
        virtual void Leave() = 0;
        virtual void Send(int peer, const std::string& bytes) = 0;
        virtual void SendLoose(int peer, const std::string& bytes) = 0;
        virtual void Drop(int peer) = 0;
        virtual int PeerCount() = 0;
        virtual void Poll(std::vector<Event>& outEvents) = 0;
    };

    // The platform's to set, before the game is made, and to take away (null)
    // after it has ended.
    void SetPlatform(Platform* platform);

    // Whether a store runs here that has rooms.
    bool IsThere();
    // What the store calls this player, and the friend at a peer; empty when
    // it does not say.
    std::string OwnName();
    std::string NameOf(int peer);

    // Opens a room to this player's friends, and says how that goes.
    void Host(int mostFriends);
    Hosting HostingState();
    // Shows the store's own list of friends over the game, to ask some of them
    // in. False when it cannot be shown: they are asked in the store's window.
    bool AskFriendsIn();

    // The room a friend asked this player into, once they said yes to it in
    // the store: while the game ran, or by starting it. Said once; 0 for none.
    std::uint64_t TakeAskedInto();
    // Goes into it: its host is peer 0, whose Joined or Left follows.
    void Join(std::uint64_t room);

    // Out of the room, hosted or joined, with everyone let go of.
    void Leave();

    // A message for a peer, sent on as the line takes it, and kept until the
    // line is there; and a peer let go of.
    void Send(int peer, const std::string& bytes);
    void Drop(int peer);
    // One that is no use late, a piece of a voice: sent at once or not at all,
    // past whatever else waits, so it may never arrive, or after one sent later.
    // It comes as a Message, and is at most MostLooseBytes.
    constexpr std::size_t MostLooseBytes = 1000;
    void SendLoose(int peer, const std::string& bytes);
    // How many peers are on the line or on their way onto it.
    int PeerCount();
    // What happened since the last call, in order, added to `outEvents`.
    void Poll(std::vector<Event>& outEvents);
}
