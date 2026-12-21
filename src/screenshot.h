// HP2Menu - native screenshots: grabs the game's back buffer in the Present hook (before the menu draws on it)
// and writes a PNG (Windows Imaging Component) on a worker thread, so the game does not stutter.
#pragma once
#include <string>

struct IDirect3DDevice8;

namespace shot {

void Request();                                           // capture at the start of the next frame
void OnFrameStart(IDirect3DDevice8* dev);                 // call first thing in the Present hook
bool TakeResult(std::string& file, bool& ok);             // once per finished save
std::string Folder();                                     // Pictures\HP2Menu (created on demand)
void OpenFolder();

}  // namespace shot
