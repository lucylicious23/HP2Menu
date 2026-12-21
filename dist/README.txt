HP2Menu - in-game mod menu for Need for Speed: Hot Pursuit 2 (PC)
https://github.com/lucylicious23/HP2Menu

Unofficial fan project. Not affiliated with or endorsed by Electronic Arts.


WHAT YOU NEED

- Need for Speed: Hot Pursuit 2 for PC with the official patch 242 (game version 1.32.20-R),
  and an executable that runs without the disc.
- The Ultimate ASI Loader as d3d8.dll in the game folder:
  https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases (d3d8-Win32.zip)
  Recommended instead: HP2WSFix, the widescreen fix. Its package already contains the loader.
  https://github.com/xan1242/hp2wsfix/releases


INSTALLING

1. Install the ASI loader or HP2WSFix first.
2. Copy the "scripts" folder from this ZIP into the game folder, next to NFSHP2.exe.
   Afterwards HP2Menu.asi and HP2Menu.ini are in the game's scripts folder.
3. Start the game and press F8 (or RB + D-pad left on an Xbox controller).

The menu checks the game version at start. With an executable it does not know, it opens,
but every feature that changes the game stays off.


UPDATING

Copy only the new HP2Menu.asi into the scripts folder. Your HP2Menu.ini keeps your settings.


SETTINGS

scripts\HP2Menu.ini holds the default settings. The menu saves every change there by itself.
Delete the file to go back to the defaults.


PROBLEMS

- If scripts\HP2Menu.log does not appear after starting the game, the ASI loader did not load
  the plugin. Check that d3d8.dll is next to NFSHP2.exe.
- The log is written in German for now. Its first lines say whether the game version was
  recognised ("OK") or not ("UNBEKANNT").
- More help, the full feature list and the source code: https://github.com/lucylicious23/HP2Menu


UNINSTALLING

Delete HP2Menu.asi, HP2Menu.ini and the other HP2Menu files in the scripts folder.
The menu does not change any game file.


LICENSE

MIT, see "HP2Menu - License.txt".
