[中文](README.md) ｜ **English**

# （OvO）NHM Toolbox

A small utility that adapts Nahimic's Sound Tracker to games that Nahimic does not know. If your laptop ships with Nahimic, this tool lets you add any game to its list so the sound tracker recognises it.

The idea behind it is simple: the sound tracker draws where a sound is coming from on screen. For people who cannot tell direction by ear, that is one more way of "seeing" sound. The hope is that more people get to use it.

**Who it is for**: mainly people who have trouble telling where a sound comes from — deaf and hard-of-hearing users, people with hearing on one side only, or anyone who keeps losing track of which side the gunfire came from. If you are not hard of hearing you can use it just as well; anyone who wants direction made visible is welcome.

**Prerequisite**: Nahimic with Sound Tracker, already installed on your machine. Most of what this tool does is adapt Sound Tracker, so without it those functions have nothing to work on. Most gaming laptops come with it.

**Do you need to install a virtual sound card?** Bridging assumes the game can output 8 channels (7.1). Your physical sound card only carries two channels, so on that path the game's audio is downmixed to stereo before Nahimic ever sees it, and the direction information is gone. Bridging inserts a virtual sound card that accepts 8 channels: the game's 8 channels go into the virtual card, this program forwards that data to the physical card for playback, and Nahimic keeps seeing a full 8-channel stream. You do not have to hunt for that virtual card — most gaming laptops have Steam installed, and Steam registers two of them; use one of those. Bridging can also be limited to the one game you pick, leaving everything else on the machine untouched (see "Two ways to use it" below). Apart from this program you do not need to download anything, and there is no runtime to install. Single-file exe, about 0.9 MB, double-click and go.

**Two settings you also need**: the game itself must be able to output multichannel audio (enable 7.1 / 5.1 / 4 channels in the game), and in Windows, audio enhancements must be set to "Device default effects" while spatial sound must be "Off". If either is wrong, the direction display will not appear. Details in "Change two settings first" below.

> This tool is free, the source is public, change it and redistribute it as you like.
> If you
> **paid**
> for it, someone made a margin on it — this tool has never authorised any paid channel.
> If you repackage and pass it on, please keep the author information and the disclaimer.

***

## What it does and does not do

**What it does not do** — said first, to be clear:

* it does not inject into games

* it does not read or write game memory

* it does not modify any game file

* it does not go online or upload anything

**What it does**:

1. It adds the program name you want to adapt to Nahimic's own whitelist, then restarts that audio service once so the change takes effect. That is "registering".

2. When needed, it carries the multichannel data the game cannot output to the physical sound card, so Nahimic can receive it. That is "bridging".

Everything happens on your own machine, and everything can be undone.

***

## What it looks like

> All screenshots below are filled with test data, not a real usage record. They are only there to show you what the interface looks like.

![Main window](screenshots/01-main.png)

| Registry                            | Full license list               | Nahimic's direction display |
| ----------------------------------- | ------------------------------- | --------------------------- |
| ![](screenshots/03-registry.png) | ![](screenshots/04-license.png) | ![](screenshots/05-osd.png) |

On first launch a disclaimer appears; you have to read it before you reach the main window:

![Disclaimer](screenshots/02-disclaimer.png)

***

## Download

Get `NHMToolbox.exe` from [Releases](../../releases) and put it in a **folder you can write to** (the Desktop, or some directory on drive D), then double-click it.

> Do not put it in a read-only place such as
> `C:\Program Files`
> — it would not be able to write its own config file and log there.

The program declares that it needs administrator rights, so a UAC prompt appears on double-click; click "Yes".

***

## Change two settings first

**Windows Settings → System → Sound → your default speaker → Properties**

* "Spatial sound" → **Off**

* "Audio enhancements" → **Device default effects** (not "Off")

Both must be exactly as above, otherwise Nahimic's processing chain does not run and the direction display never appears.

**In-game settings**

Set audio output to multichannel: 7.1, 5.1 or 4.0 all work. The game itself has to support multichannel output.

***

## Two ways to use it

### 1. Basic use: register (enough most of the time)

1. Start the game first

2. Click "Add a game" at the bottom left

3. Click "Grab running programs" and pick the game's own executable from the list

4. Click "Start"; when "Add complete" appears, you are done

5. You can close the tool afterwards

Registering only adds one line to Nahimic's list. You do not need to keep this tool running while you play.

### 2. Advanced use: bridge (direction display appears but does not move)

**First work out which case you are in.** Without bridging, start the game and watch whether the direction display **moves with the sound**:

* **It moves** → you do not need bridging; registering is enough

* **It appears but does not move** → you need bridging

Why that happens: many games support 8 channels, but a physical stereo card only offers two, so the multichannel data is cut off along the way, Nahimic receives no direction information, and the display does not move.

**How to bridge**

1. Your machine needs a virtual sound card, or a physical card that supports 7.1. With Steam installed you normally get two virtual cards; use one of those.

2. In the Bridge card, click the device field; it scans every sound device on the machine.

3. Left-click a device that supports up to 7.1; it switches to 7.1 automatically.

4. Choose where the sound goes:

   * **Route all via bridge**: move the system default output to the virtual card

   * **Pick game**: send only one game's sound to the virtual card (recommended, smallest impact)

   * **Manual mode**: you switch it yourself in the volume mixer

5. Click "Start bridge". The program moves the game's 8-channel output to the physical card unchanged, Nahimic receives it, and the direction display goes back to normal.

**Leaving bridging**: close the tool normally, or click "Stop bridge"; output switches back to the previous device automatically.

**If you kill it from Task Manager**, output is not switched back. The sound icon in the Windows tray may still show the old device; one reboot fixes it, or switch the output device back and forth manually and the sound returns.

**Bridging adds a little latency**, because the audio is no longer passed straight through — one extra hop is involved. You can watch the current figure in the "On-screen" overlay. It shows up as slight audio/video desync that is usually not noticeable. If you want it lower, use a low-latency virtual sound card.

***

## The other buttons

**Nahimic fix** — Nahimic often reports "this device may not be supported"; this button repairs that.

**Console status** — "Normal" means the Nahimic console can open. "Open tracker" jumps straight to the Sound Tracker page inside Nahimic, so you do not have to hunt for it.

**Inject** — experimental, **off by default; if you never touch it, it does nothing**. Nahimic tries to push its own module into almost every process, which conflicts with the anti-cheat of some games. This button blocks that injection layer, and you can switch it back at any time with everything restored exactly as before. If unsure, leave it off.

**Registry** — every game you have adapted. Click delete to remove one.

Nahimic has an automatic registration mechanism of its own, so entries you never added sometimes show up here. Those have a blue "Permit" button on the right; ignore it, click the red delete to remove the entry.

For safety, factory entries cannot be deleted — only the ones you added yourself.

**License** — this is Nahimic's own list of "which programs it knows"; the registry is "which ones you added". When the program registers a game it adds one line to this license list, creates one entry in the registry, then restarts the service once — all three steps and the adaptation counts as done. The 65 factory entries come from the vendor: do not touch them, you do not need to. Open it and read; the table is read-only.

**Restore factory state** — puts the list back the way it was before you used this tool.

***

## What it leaves on your machine

**Just two files, both next to the exe:**

* `NHMToolbox.ini` — configuration, created on first run

* `NHMToolbox.log` — run log, one block per launch, handy when something goes wrong

Nothing else is written anywhere: no `AppData`, no `Temp`, no services, no scheduled tasks, no autostart, no event log, no network.

**One more thing to be clear about**: before each change to Nahimic's list, the program leaves a backup inside **Nahimic's own directory**, named like `WhiteApps.dat.bak-20261230-155819`, keeping the latest 5. Before "Restore factory state" it leaves another one with a `-pre-pure` suffix. Those backups live in **Nahimic's directory**, not in this program's folder.

***

## Requirements

* Windows 10 / 11, 64-bit (other versions untested, not guaranteed)

* Nahimic installed (without it the tool is pointless; it will tell you it cannot find it)

* Administrator rights on first run

**What this was verified on**

The author tested on one machine only; other setups were not tried. Listed so you can compare:

* a Mechrevo laptop

* Windows 11 23H2

* Nahimic 1.10.15

* audio driver (SWC) 4.11.4

**If your versions differ, do not blame the tool right away.** These behaviours were built around the Nahimic version above; a very different version may behave differently. When it does not work, paste those version lines into the issue — far more useful than describing "the direction display does not show".

***

## Documentation

| File                                             | What it is                                |
| ------------------------------------------------ | ----------------------------------------- |
| [Guide · handwritten](docs/使用说明-手写版.md)              | Written by the author, in his own words   |
| [Guide · AI version](docs/使用说明-AI版.md)               | Walks through each part of the UI, and what to check when something breaks |
| [Disclaimer · full](docs/免责声明-完整版.md)                 | The whole text                            |
| [Disclaimer · short](docs/免责声明-简易版.md)                | The seven points in the Chinese start-up dialog |
| [Nahimic Sound Tracker · factory list](docs/Nahimic声音追踪-原厂适配表.md) | What Nahimic officially supports today    |

These documents are also built into the program (compiled into the exe, no need for the md files next to it); click "?" at the top right to read them.

***

## Language support

**Chinese** is the original. **English** ships with the program: the language pack is [`lang/en-US.nhmlang`](lang/en-US.nhmlang) in this repository (generated by AI; I have not proofread every line). **Other languages** are not bundled — the program has "Import language pack…", so prepare one yourself or use one somebody else made.

Two steps: download [`lang/en-US.nhmlang`](lang/en-US.nhmlang) → click "Import language pack…" and pick it. The interface switches immediately. After importing, the content is stored in your configuration, so the file can be deleted and the next launch is still in English.

**Of the long texts, only the handwritten guide follows the language**: it has a full translation and switches together with the interface. The disclaimer and the AI-version guide stay Chinese; the Chinese text is authoritative.

**The license list is not translated except in Chinese**: in the Chinese interface those program names have Chinese equivalents (74 entries built in); in any other language the vendor's own English names are shown as-is. This does not affect the registry — entries there can be named or annotated however you like, in any language, and they display exactly as you typed them.

To add a language yourself, see the [translator guide](docs/翻译须知.md).

***

## Building it yourself

You need the mingw64 toolchain from [MSYS2](https://www.msys2.org/):

```
pacman -S mingw-w64-x86_64-gcc
```

Then, from the **repository root** (the script enters `src/` itself and finds the mingw64 bin itself):

```
powershell -ExecutionPolicy Bypass -File build.ps1
```

The build commands themselves are:

```
windres -i app.rc -o app-res.o
g++ Shell.cpp bridge.cpp nahi.cpp app-res.o -o NHMToolbox.exe \
    -mwindows -municode -lgdiplus -lole32 -loleaut32 -luuid -lz \
    -lcomdlg32 -lshell32 -lsetupapi -static -s -O2
```

`-static` links the runtime in, so the resulting exe needs no extra DLLs.

***

## Credits

The idea for "Inject" comes from [samgeorg777/nahimic-game-crash-fix](https://github.com/samgeorg777/nahimic-game-crash-fix) on GitHub (MIT) — it identified which module Nahimic actually injects and which file must not be touched. This tool was researched and implemented locally after reading that project's description of the problem.

## About AI involvement

The program was written by AI; I did not type the code myself. On the text side: `docs/使用说明-手写版.md` is written by me, everything else is what I told the AI in my own words and it turned into prose. What the tool does, how each part of the UI is used, and what counts as working are my decisions; where something was wrong or felt awkward to use, I said so, it was changed, I tried again — several days of back and forth to get here. Where a document disagrees with the program, that is my oversight: the program's actual behaviour is what counts. If you find something inaccurate, open an issue and say so.

***

## License

[MIT](LICENSE). Use it, change it, republish it — just keep the copyright notice.

Please read the [disclaimer](docs/免责声明-完整版.md) once before using it.

***

## Translation notes

To add a language to this tool, read the [translator guide](docs/翻译须知.md): it covers the file format, which characters must not be touched, and how to check your work.

One thing to remember: **the interface width is fixed, so please keep translations short.** Overlong text is truncated with an ellipsis; nothing breaks and no button moves, but **the author will not re-lay-out the interface for a particular language**. If you genuinely need that, fork the source and build your own version — the code is in "Building it yourself" above, MIT, change and redistribute freely. The tightest spots are the three narrow card titles and their status words, dialog buttons, and the "license" tags on registry rows; button labels should stay within roughly four or five Chinese characters, or a dozen-odd characters in other scripts.

**You may write the handwritten guide yourself.** It opens with a note from the author — translate that as it stands; the usage section after it, you may translate or rewrite in your own words rather than copying mine. Just add a note saying that part was written by the translator, not by the author. Or skip mine entirely, write your own guide, compile it in and label it as a non-author handwritten guide.

Whether a translation reads well is something only you can judge — I do not read other languages. The long texts are not stored once per language: every extra language means another large block of text pressed into the configuration, and changing one sentence later would mean syncing it across every language, where things get missed. So the long texts stay Chinese, always.
