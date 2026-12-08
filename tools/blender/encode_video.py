"""Encode the recorded walkthrough frames (SmartVilla.exe --record DIR) to an H.264 MP4 using
Blender's built-in FFmpeg (no separate encoder download).

  blender -b --factory-startup --python tools/blender/encode_video.py -- <frames dir> <out.mp4> [fps]
"""
import bpy, os, sys

args = sys.argv[sys.argv.index("--") + 1:]
src, out = os.path.abspath(args[0]), os.path.abspath(args[1])
fps = int(args[2]) if len(args) > 2 else 30
frames = sorted(f for f in os.listdir(src) if f.lower().endswith((".jpg", ".png")))
if not frames: sys.exit("no frames in " + src)

scene = bpy.context.scene
probe = bpy.data.images.load(os.path.join(src, frames[0]))
# H.264 needs even dimensions (a 1080p window can give a 1055-pixel client area)
scene.render.resolution_x, scene.render.resolution_y = probe.size[0] // 2 * 2, probe.size[1] // 2 * 2
scene.render.resolution_percentage = 100
scene.render.fps = fps
scene.frame_start, scene.frame_end = 1, len(frames)

seq = scene.sequence_editor_create()
strips = seq.strips if hasattr(seq, "strips") else seq.sequences      # Blender 4.4+ renamed the collection
strip = strips.new_image("walkthrough", os.path.join(src, frames[0]), channel=1, frame_start=1)
for f in frames[1:]:
    strip.elements.append(f)
strip.colorspace_settings.name = "sRGB"
scene.view_settings.view_transform = "Standard"                       # frames are already tone mapped

r = scene.render
r.image_settings.media_type = "VIDEO" if hasattr(r.image_settings, "media_type") else None
r.image_settings.file_format = "FFMPEG"
r.ffmpeg.format = "MPEG4"
r.ffmpeg.codec = "H264"
r.ffmpeg.constant_rate_factor = "HIGH"
r.ffmpeg.ffmpeg_preset = "GOOD"
r.ffmpeg.gopsize = fps
r.filepath = out
bpy.ops.render.render(animation=True)
print("ENCODED", out, len(frames), "frames at", fps, "fps")
