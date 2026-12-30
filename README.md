# VoiceMidi

**Hum a melody into your microphone and drag the notes into your music program.** A VST3 effect for Windows, made for FL Studio.

[![Explainer: record a hummed melody, see the notes, listen to them, choose a key, drag them into the piano roll and play live](docs/explainer.gif)](docs/explainer.mp4)

<sub>35 seconds, no sound. It shows the real plugin with a computer-generated test melody. The piano roll is a drawing.</sub>

**[⬇ Download the latest version](../../releases/latest)** · Windows 10 and 11, 64-bit

## Features

- **Humming to notes:** record up to 2 minutes. The notes appear a moment later, and a white line shows where your voice really was.
- **Drag and drop:** drag the notes into the piano roll or onto an instrument, or save them as a MIDI file.
- **Key:** choose a major or minor key, or your own set of notes. Wrong notes move to the nearest one that fits. You can change the key later without recording again.
- **Key finder:** suggests keys from your melody or from 30 seconds of your song.
- **Live:** play an instrument such as Analog Lab while you hum. Works in FL Studio.
- **Private:** everything is calculated on your computer. The plugin makes no internet connection.

## Install

1. Download the ZIP from the [latest release](../../releases/latest) and extract it.
2. Save your project and close FL Studio.
3. Double-click `Setup.cmd` and allow the change. Or copy the folder `VoiceMidi.vst3` to `C:\Program Files\Common Files\VST3` yourself.
4. In FL Studio, choose **Options**, **Manage plugins**, **Find installed plugins**.

> [!NOTE]
> The files are not code-signed, so Windows may warn you the first time you start the setup.

## Use it in FL Studio

1. Open the mixer with `F9` and choose your microphone as the input of a free track.
2. Load **VoiceMidi** in an effect slot of that track.
3. Click **Record**, hum, and click **Stop**.
4. Hold **Drag notes** with the mouse and drop the notes in the piano roll.

### Play an instrument live

1. Load your instrument, for example Analog Lab.
2. Open the gear at the top left of its window and set the MIDI **Input port** to **1**.
3. Do the same for VoiceMidi, but set the **Output port** to **1**.
4. Click **Live**, then **Send test notes**. You should hear three notes from the instrument.
5. Hum. Your microphone is muted meanwhile, so you only hear the instrument.

![VoiceMidi in live mode](package/images/live.png)

### Get the notes right

Hum one voice without music from your speakers, and separate repeated notes a little: "da da da" works better than "mmm".

## How well it is tested

VoiceMidi is used in FL Studio on Windows 11. The note detection is measured with computer-generated humming, and the plugin passes Steinberg's VST3 validator. It has not been measured with many real voices or tested in other music programs yet. If something doesn't work, please open an issue.

## Build it yourself

You need Git Bash on Windows. The tools are downloaded into `tools/` (about 350 MB plus the VST3 SDK).

```bash
bash tools/download-tools.sh
bash build.sh plugin
```

The plugin ends up in `build/VoiceMidi.vst3`.

## Credits

Note recognition uses the [Basic Pitch](https://github.com/spotify/basic-pitch) model by Spotify and [ONNX Runtime](https://onnxruntime.ai) by Microsoft. The plugin is built with Steinberg's VST 3 SDK. All licenses are in [LICENSES.txt](LICENSES.txt). VST is a trademark of Steinberg Media Technologies GmbH.

VoiceMidi is made by Outsideuni and is not affiliated with Image-Line.
