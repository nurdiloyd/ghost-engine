#pragma once

#include <cstdint>
#include <string>

// The saves of one Steam account (Sands, the user's word of 2026-12-30): two
// people who share a computer each keep their own, and neither's Steam Cloud
// takes the other's. The folder is the account's number inside the game's
// saves/, "saves/67125541", which is what a Steam Cloud path writes
// {Steam3AccountID} for:
//
//     WinAppDataLocal, <title>/saves/{Steam3AccountID}, *.save
//
// The number says who somebody is, so the log, which goes with a crash's
// report, never names it.
namespace AccountSaves
{
    // The folder `accountId` keeps its saves in, made if it is not there.
    //
    // An account that has nothing there yet takes what lies in saves/ itself,
    // all of it or, where one file will not move, none: a world begun before
    // saves were kept by account, or on a day Steam was not there. What Steam
    // puts there for itself (steam_autocloud.vdf) is nothing of the game's.
    //
    // 0, no account known: the only account that has a folder there, since a
    // computer of one person's has nobody else to mistake them for; else
    // saves/ itself, which is also the answer where a folder cannot be made
    // or filled. So a world that is there is never left out of sight.
    std::string Folder(const std::string& savesDirectory, uint32_t accountId);
}
