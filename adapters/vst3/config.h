#pragma once

#define PLUG_NAME "Timecode Toolkit"
#define PLUG_MFR "TimecodeToolkit"
#define PLUG_VERSION_HEX 0x00010000
#define PLUG_VERSION_STR "0.1.0"
#define PLUG_UNIQUE_ID 'TcTk'
#define PLUG_MFR_ID 'Rmto'
#define PLUG_URL_STR "https://github.com"
#define PLUG_EMAIL_STR "support@example.com"
#define PLUG_COPYRIGHT_STR "Copyright 2026 Charles Van Alst Danner"
#define PLUG_CLASS_NAME TimecodeToolkitVST3

#define BUNDLE_NAME "Timecode Toolkit"
#define BUNDLE_MFR "TimecodeToolkit"
#define BUNDLE_DOMAIN "org"
#define SHARED_RESOURCES_SUBPATH "TimecodeToolkit"

// Logic hosts an AU music effect in an instrument-like slot. Allow it to run
// without a sidechain for generation, or with stereo input for conversion.
#define PLUG_CHANNEL_IO "0-2 2-2"
#define PLUG_LATENCY 0
#define PLUG_TYPE 0
#define PLUG_DOES_MIDI_IN 1
#define PLUG_DOES_MIDI_OUT 1
#define PLUG_DOES_MPE 0
#define PLUG_DOES_STATE_CHUNKS 0
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 800
#define PLUG_HEIGHT 620
#define PLUG_FPS 30
#define PLUG_SHARED_RESOURCES 0
#define PLUG_HOST_RESIZE 1

#define AUV2_ENTRY TimecodeToolkitVST3_Entry
#define AUV2_ENTRY_STR "TimecodeToolkitVST3_Entry"
#define AUV2_FACTORY TimecodeToolkitVST3_Factory
#define AUV2_VIEW_CLASS TimecodeToolkitVST3_View
#define AUV2_VIEW_CLASS_STR "TimecodeToolkitVST3_View"

#define VST3_SUBCATEGORY "Fx"
