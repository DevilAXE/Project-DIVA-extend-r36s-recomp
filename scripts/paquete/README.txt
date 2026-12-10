DivaExtendRecomp: Hatsune Miku -Project DIVA- extend, native on Windows
=======================================================================
(Español: LEEME.txt)

You need YOUR OWN copy of the game: the Japanese PSN ISO, NPJH50465 v1.01.
This package contains nothing from the game: no files, no keys, no code generated from it.

Getting started
---------------
1. Unzip this folder anywhere (preferably a path without unusual characters).
2. Open DivaExtendRecomp.exe.
3. Click "Choose ISO" and pick your ISO.
4. Click "Prepare Game". It takes about 5 minutes, once:
   - it checks the ISO and extracts it into game\jp;
   - it decrypts the executable with pspdecrypt, downloaded once from its official page
     (github.com/John-K/pspdecrypt) and checked against its SHA256 hash;
   - it translates the game code to C and compiles it with Zig, also downloaded once
     (ziglang.org, about 100 MB) and checked the same way;
   - it builds the English and Mexican Spanish versions.
5. Click PLAY.

Requirements: Windows 10 or 11 (64-bit) and a GPU with OpenGL 3.3 (without one there is a slower
software mode). Internet only the first time you prepare the game.

Keyboard: arrows = D-pad · Z = × · X = ○ · A = □ · S = △ · Q / W = L / R ·
Enter = START · Backspace = SELECT. Xbox-compatible controllers work out of the box.
Hold Tab to skip logos and loading faster. F11 or Alt+Enter: fullscreen.

Launcher options
----------------
- Language: English, Español (México) or the original Japanese. The first time it picks your
  Windows language. Song titles and lyrics stay in Japanese, and EASY, COOL, PERFECT… in English,
  as in the original game. You can also install a third-party translation: drag its .xdelta patch
  or translated ISO onto the window.
- DLC: add .EDAT packs (folders or .zip). Then import them in the game:
  Options → Import Additional Data (in Japanese, 追加データインポート).
- 60 FPS (experimental), VSync, 1x–8x resolution, fullscreen, volume.

Your saves are in game\data\ms\PSP\SAVEDATA ("Saves" button).

Third-party components and licenses: AVISOS.txt and the licencias folder.
More information and source code: https://github.com/abdiCobos/DivaExtendRecomp
This project is not affiliated with SEGA or Crypton Future Media.
