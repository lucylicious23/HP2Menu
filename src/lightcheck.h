#pragma once
#include <string>

struct IDirect3DDevice8;

// The light check (v0.39): one key press takes a row of small pictures of the same moment, each drawn with a different
// question (roadlight.h, Check), and writes down every part of the track with what became of it. Made for finding places
// where the light on the track is missing.
namespace lightcheck {

extern bool withShot;  // every screenshot also starts a check
extern int view;       // roadlight::Check that stays on the screen, 0 = none

void Init(const char* folder);           // where the pictures go; made when the first one is taken
void Start();                            // begins with the next picture
void OnPresent(IDirect3DDevice8* dev);   // first thing in the Present hook: the picture is complete, the menu is not in it yet
bool TakeResult(std::string& name, bool& ok);

}  // namespace lightcheck
