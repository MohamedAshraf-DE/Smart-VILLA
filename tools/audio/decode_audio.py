"""Decode a compressed audio file to mono 44.1 kHz 16-bit WAV with Blender's audaspace (Phase 6).

Used once to turn the Freesound preview of #505321 (CC0, marcelweiss) into the WAV that
tools/audio/build_engine_layers.py cuts the engine layers from. Blender is already a build
tool of this project, so no extra decoder (ffmpeg etc.) is needed.
Usage: blender -b --factory-startup --python tools/audio/decode_audio.py -- in.mp3 out.wav
"""
import sys
import aud

argv = sys.argv[sys.argv.index("--") + 1:]
s = aud.Sound(argv[0]).resample(44100, True).rechannel(1)
s.write(argv[1], rate=44100, channels=1, format=aud.FORMAT_S16, container=aud.CONTAINER_WAV, codec=aud.CODEC_PCM)
print("decoded", argv[1])
