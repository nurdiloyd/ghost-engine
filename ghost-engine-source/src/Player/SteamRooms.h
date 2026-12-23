#pragma once

#include <cstdint>

// The rooms a game opens to its player's friends (StoreRooms), on Steam: a
// lobby of friends, who are asked in from Steam's own list, and a line to each
// of them over Steam's relays, which reach a player behind any router and show
// nobody's address. SteamPlatform starts it once Steam runs, hands it what
// Steam has to say, and ends it.
//
// A machine hosts by making the lobby and listening; one that was asked in
// enters the lobby, reads who its host is and connects to them. A host takes a
// connection from who is in the lobby alone. What a game sends is put on the
// connection as one stream of bytes, a length before each message, in pieces
// Steam takes (a world long played is many megabytes, a piece half of one at
// most), and as fast as the connection bears it.
namespace SteamRooms
{
    // `find` gives a function of Steam's library by its name. False, and no
    // rooms, where one is missing: an SDK's version older or newer than the
    // one this was written to.
    bool Start(void* (*find)(const char* name));
    void Stop();

    // Something Steam said, and the answer to something asked of it.
    void TakeCallback(int32_t callback, const void* parameter, int32_t size);
    void TakeAnswer(uint64_t call, int32_t callback, const void* parameter, int32_t size, bool isFailed);
}
