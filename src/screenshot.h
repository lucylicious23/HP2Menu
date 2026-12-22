// HP2Menu - native screenshots: grabs the game's back buffer in the Present hook, before the menu draws on it
// (or, on request, after it, so the picture shows the menu)
// and writes a PNG (Windows Imaging Component) on a worker thread, so the game does not stutter.
#pragma once
#include <string>

struct IDirect3DDevice8;

namespace shot {

void Request(bool withMenu = false);                      // capture the next frame, without or with the menu
void OnFrameStart(IDirect3DDevice8* dev);                 // call first thing in the Present hook
void OnFrameEnd(IDirect3DDevice8* dev);                   // call after the menu has drawn
bool TakeResult(std::string& file, bool& ok);             // once per finished save
bool SaveSmall(IDirect3DDevice8* dev, const std::string& path);  // now, every second pixel; several may be written at once
std::string Folder();                                     // Pictures\HP2Menu (created on demand)
void OpenFolder();

}  // namespace shot
