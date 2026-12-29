// Bringing in progress from another copy of the game: an Android phone, an iPhone, another computer or a backup.
#pragma once
#include <string>
// Looks in the folder "Import" inside the save folder. A save found there takes the place of the current one, which moves to "Backups".
// Call before the game starts. Returns what to tell the player, or nothing.
std::string saves_import(const std::string &save_dir);
