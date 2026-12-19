<p align="center">
  <img src="docs/images/icon.png" width="96" alt="Shelf icon">
</p>

<h1 align="center">Shelf</h1>

<p align="center">
  <b>A fast, good-looking file explorer for Windows.</b><br>
  Tabs, two folders side by side, instant search with Everything, and a preview for almost anything.
</p>

<p align="center">
  <img alt="Windows 10 | 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0A84FF">
  <img alt="version 0.5" src="https://img.shields.io/badge/version-0.5-30D158">
  <img alt="license GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-8E8E93">
  <img alt="free no ads, no tracking" src="https://img.shields.io/badge/free-no%20ads,%20no%20tracking-FF9F0A">
</p>

<p align="center">
  <a href="https://github.com/ExecPath7/Shelf/releases/latest/download/Shelf.zip"><b>⬇️ Download Shelf (zip)</b></a>
</p>

<p align="center">
  <img src="docs/images/tiles.png" width="900" alt="Shelf showing a folder of photos as large tiles, with a preview on the right">
</p>

## Get started

1. [Download Shelf](https://github.com/ExecPath7/Shelf/releases/latest/download/Shelf.zip) and unpack it anywhere.
2. Open `Shelf.exe`. There's nothing to install.
3. Optional: install the free [Everything](https://www.voidtools.com/) by voidtools. Shelf finds it by itself, and searching your whole PC becomes instant.

> [!NOTE]
> Shelf isn't signed with a paid certificate, so Windows may say "Windows protected your PC" the first time. Choose **More info**, then **Run anyway**. The whole source is here if you'd rather build it yourself.

## Features

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/split.png" alt="Two folders next to each other"><br>
      <b>Split view</b><br>
      Two folders side by side (<kbd>Ctrl</kbd>+<kbd>&#92;</kbd>). Drag between them, or copy and move with <kbd>F7</kbd> and <kbd>F8</kbd>.
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/jump.png" alt="The command box listing themes"><br>
      <b>Go anywhere</b><br>
      <kbd>Ctrl</kbd>+<kbd>K</kbd> finds folders, files and commands as you type.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/code.png" alt="A Python file with colored code and line numbers"><br>
      <b>Quick look</b><br>
      Press <kbd>Space</kbd> for a big preview. Code gets colors and line numbers.
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/song.png" alt="A song playing in quick look with its cover"><br>
      <b>Plays music and video</b><br>
      Right inside quick look, with a bar to skip through.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/duplicates.png" alt="Two sets of duplicate files"><br>
      <b>Finds duplicates</b><br>
      Compares what's really inside the files, then picks the extra copies for you. You decide what goes to the Recycle Bin.
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/home.png" alt="The Home page with drives and pinned folders"><br>
      <b>Home</b><br>
      Your drives, pinned folders, the folders you use most and your newest files.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/light.png" alt="Shelf in a light theme"><br>
      <b>20 themes</b><br>
      Light and dark, or pick your own colors, font, background picture and corner style.
    </td>
  </tr>
</table>

**Also in there:** size map of what takes up space · groups by date, type or size · colors for single folders · rename many files at once · makes and opens ZIP files · undo for delete, move, copy and rename · pastes a copied picture or text as a file · SHA-256 checksums · Hebrew and other right-to-left file names.

## Keyboard shortcuts

| Keys | What they do |
|---|---|
| <kbd>Ctrl</kbd>+<kbd>K</kbd> | Go to a folder, find a file, run a command |
| <kbd>Ctrl</kbd>+<kbd>F</kbd> / <kbd>Ctrl</kbd>+<kbd>L</kbd> | Search / type a path |
| <kbd>Ctrl</kbd>+<kbd>&#92;</kbd>, <kbd>F6</kbd> | Split view, switch sides |
| <kbd>F7</kbd> / <kbd>F8</kbd> | Copy / move to the other side |
| <kbd>Space</kbd> | Quick look |
| <kbd>Ctrl</kbd>+<kbd>T</kbd> / <kbd>W</kbd> / <kbd>Shift</kbd>+<kbd>T</kbd> | New tab / close it / bring it back |
| <kbd>Ctrl</kbd>+<kbd>1</kbd> / <kbd>2</kbd> / <kbd>3</kbd> | List / tiles / size map |
| <kbd>F2</kbd> | Rename, one or many |
| <kbd>Ctrl</kbd>+<kbd>Z</kbd> | Undo |

The full list is in Settings > Shortcuts.

## Good to know

- Want Shelf to open your folders instead of Windows Explorer? Turn on <b>Settings > General > Open folders with Shelf</b>. It covers folders, drives and <kbd>Win</kbd>+<kbd>E</kbd>, and turning it off puts everything back. Turn it off before you delete Shelf.
- Windows Explorer stays on your PC. Some programs open it directly, and you can always get to it with <b>Open in Windows Explorer</b> in Shelf's right-click menu.
- Phones connected by USB and ZIP files with a password aren't supported yet.
- Shelf never connects to the internet and collects nothing. Settings are stored in `HKEY_CURRENT_USER\Software\Shelf`.
- `Test Shelf.cmd` checks the parts that touch your files, inside its own temporary folder.

## Build it yourself

You need CMake and MinGW-w64 (GCC 13 or newer):

```
cmake -S src -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Every push is also built by [GitHub Actions](.github/workflows/build.yml).

## Made by

ExecPath7, with a lot of help from Claude, Anthropic's AI: I decide what Shelf should do and test it on my PC, Claude writes the code. It matches my other apps, [EarShape EQ](https://github.com/ExecPath7/EarShapeEQ) and [Pulse](https://github.com/ExecPath7/Pulse).

## License

[GPL-3.0](LICENSE.txt). The font and libraries inside keep their own licenses, see [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
