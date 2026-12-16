"""Imports world/export/pcg/*.png into the Unreal workspace as uncompressed linear textures (run before pcg_forest.py;
an import in the same editor session as the PCG execution would stall it)."""
import os
import unreal

PCG = os.path.join(os.environ["SV_ROOT"], "world", "export", "pcg")
for name in ("site", "site2"):
    t = unreal.AssetImportTask()
    for k, v in dict(filename=os.path.join(PCG, name + ".png"), destination_path="/Game/Masks", destination_name="T_" + name,
                     automated=True, replace_existing=True, save=False).items():
        t.set_editor_property(k, v)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t])
    tex = unreal.load_asset("/Game/Masks/T_" + name)
    tex.set_editor_property("srgb", False)
    tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)   # BGRA8
    tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    unreal.log("SVUE mask %s %s" % (name, unreal.EditorAssetLibrary.save_loaded_asset(tex, False)))
