"""Contact sheet of screenshots (Blender background mode, no extra Python packages).
  blender -b --factory-startup --python tools/blender/contact_sheet.py -- out.png COLUMNS TILE_WIDTH img1 img2 ...
TILE_WIDTH may be given as WxH (e.g. 256x256 for square thumbnails); default height is 16:9.
"""
import bpy, sys, os, numpy as np
a = sys.argv[sys.argv.index('--') + 1:]
out, cols = a[0], int(a[1]); files = a[3:]
W, H = (int(v) for v in a[2].split('x')) if 'x' in a[2] else (int(a[2]), int(a[2]) * 9 // 16)
rows = (len(files) + cols - 1) // cols
sheet = np.zeros((rows * H, cols * W, 4), dtype=np.float32); sheet[..., 3] = 1
for i, f in enumerate(files):
    im = bpy.data.images.load(f); im.scale(W, H)
    px = np.array(im.pixels[:], dtype=np.float32).reshape(H, W, 4)
    r = rows - 1 - i // cols; c = i % cols
    sheet[r*H:(r+1)*H, c*W:(c+1)*W] = px
o = bpy.data.images.new('s', cols * W, rows * H); o.pixels[:] = sheet.ravel()
o.filepath_raw = out; o.file_format = 'PNG'; o.save()
