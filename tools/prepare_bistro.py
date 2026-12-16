"""Convert the ORCA Bistro v5.2 archive into the Sandbox's static glTF format."""

import argparse
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile


def set_interior_lamp_strength(asset, strength):
    # Only the restaurant's lamps. Keep shop signs, string lights and street lamps unchanged.
    lamps = {"MASTER_Interior_01_Paris_Lantern", "Paris_Ceiling_Lamp",
             "Paris_CeilingFan", "Paris_Wall_Light_Interior"}
    extension = "KHR_materials_emissive_strength"
    count = 0
    for material in asset["materials"]:
        if material.get("name") not in lamps or "emissiveTexture" not in material:
            continue
        material.setdefault("extensions", {}).setdefault(extension, {})["emissiveStrength"] = strength
        count += 1
    if count and extension not in asset.setdefault("extensionsUsed", []):
        asset["extensionsUsed"].append(extension)
    return count


def set_bistro_sidedness(material):
    # Blender exports these FBX materials as double-sided by default. Preserve thin surfaces.
    name = material["name"].lower()
    thin_surface = any(word in name for word in ("doublesided", "curtain", "cloth", "fabric", "flowers"))
    material["doubleSided"] = thin_surface or material.get("alphaMode") == "MASK"


def set_bistro_window_glass(material):
    # These window panes have fully opaque base-color textures in the FBX conversion.
    if material["name"] in {"MASTER_Glass_Exterior", "TransparentGlass.DoubleSided"}:
        material["alphaMode"] = "BLEND"
        material["doubleSided"] = True
        pbr = material["pbrMetallicRoughness"]
        pbr.setdefault("baseColorFactor", [1, 1, 1, 1])[3] = 0.25


def export_geometry(source, output):
    import bpy

    bpy.ops.wm.read_factory_settings(use_empty=True)
    from mathutils import Matrix, Vector

    combined = source.stem == "Bistro"
    if combined:
        # Both FBXs include the restaurant facade. Match shared mesh centers in world units.
        bpy.ops.import_scene.fbx(filepath=str(source.with_name("BistroExterior.fbx")), use_image_search=False)
        exterior = list(bpy.context.scene.objects)
        for obj in exterior:
            if not obj.parent:
                obj.matrix_world = Matrix.Scale(0.625, 4) @ obj.matrix_world
        bpy.context.view_layer.update()
        def mesh_key(obj):
            return (len(obj.data.vertices), tuple(slot.name.split(".")[0] for slot in obj.material_slots))

        def center(obj):
            return obj.matrix_world @ (sum((Vector(v) for v in obj.bound_box), Vector()) / 8)

        facade = {}
        for obj in exterior:
            if obj.type == "MESH":
                facade.setdefault(mesh_key(obj), []).append(center(obj))
        # Use the interior camera and leave the street entrance open.
        for obj in exterior:
            if obj.type == "CAMERA" or obj.name == "dOORS_2":
                bpy.data.objects.remove(obj, do_unlink=True)
        exterior_ids = {obj.as_pointer() for obj in bpy.context.scene.objects}
        bpy.ops.import_scene.fbx(filepath=str(source.with_name("BistroInterior.fbx")), use_image_search=False)
        for obj in list(bpy.context.scene.objects):
            if obj.as_pointer() in exterior_ids or obj.type != "MESH":
                continue
            if obj.name.startswith("Bistro_Research_Exterior_"):
                duplicate = any((center(obj) - c).length < 0.025 for c in facade.get(mesh_key(obj), []))
                if duplicate or obj.name.endswith("_3a60013"):
                    bpy.data.objects.remove(obj, do_unlink=True)
    else:
        bpy.ops.import_scene.fbx(filepath=str(source), use_image_search=False)
    textures = {}
    for material in bpy.data.materials:
        images = [node.image for node in material.node_tree.nodes if node.type == "TEX_IMAGE" and node.image]
        textures[material.name] = {
            Path(image.filepath).stem.rsplit("_", 1)[-1]: Path(image.filepath).name for image in images
        }
        material.use_nodes = False

    # Keep the source scale and world positions. Joining groups the static geometry by material.
    bpy.ops.object.select_all(action="DESELECT")
    meshes = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
    for mesh in meshes:
        mesh.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    bpy.context.object.name = source.stem
    bpy.ops.export_scene.gltf(
        filepath=str(output / source.with_suffix(".gltf").name),
        export_format="GLTF_SEPARATE",
        export_tangents=True,
        export_cameras=True,
        export_lights=True,
    )
    (output / "texture_sources.json").write_text(json.dumps(textures), encoding="utf-8")


def prepare_assets(archive, blender, destination, max_size, scene, lamp_strength):
    from io import BytesIO
    from PIL import Image, ImageOps
    import numpy as np

    prefix = "Bistro_v5_2/"
    with TemporaryDirectory(dir=destination.parent.parent, prefix=".bistro-") as scratch:
        work = Path(scratch)
        output = work / "assets"
        output.mkdir()
        with ZipFile(archive) as source:
            parts = ("BistroExterior", "BistroInterior") if scene == "Bistro" else (scene,)
            for part in parts:
                source.extract(prefix + part + ".fbx", work)
            fbx = work / prefix / (scene + ".fbx")
            subprocess.run(
                [str(blender), "--background", "--factory-startup", "--python-exit-code", "1",
                 "--python", str(Path(__file__).resolve()), "--", str(fbx), str(output)],
                check=True,
            )
            gltf = output / (scene + ".gltf")
            asset = json.loads(gltf.read_text(encoding="utf-8"))
            texture_sources = output / "texture_sources.json"
            sources = json.loads(texture_sources.read_text(encoding="utf-8"))
            texture_sources.unlink()
            texture_paths = {Path(name).name.casefold(): name for name in source.namelist() if "/Textures/" in name}
            textures = {}
            cutout_textures = set()
            (output / "Textures").mkdir()

            def convert_texture(kind, filename):
                if (kind, filename) in textures:
                    return {"index": textures[kind, filename]}
                if filename:
                    data = source.read(texture_paths[filename.casefold()])
                    with Image.open(BytesIO(data)) as dds:
                        two_channel = getattr(dds, "pixel_format", "") in ("BC5", "BC5S")
                        pixels = dds.convert("RGBA" if kind == "BaseColor" else "RGB")
                    pixels.thumbnail((max_size, max_size), Image.Resampling.LANCZOS)
                    if kind == "Normal":
                        red, green, blue = pixels.split()
                        if two_channel:
                            x = np.asarray(red, dtype=np.float32) / 127.5 - 1.0
                            y = np.asarray(green, dtype=np.float32) / 127.5 - 1.0
                            z = np.sqrt(np.maximum(1.0 - x * x - y * y, 0.0))
                            blue = Image.fromarray(np.rint(z * 127.5 + 127.5).astype(np.uint8))
                        pixels = Image.merge("RGB", (red, ImageOps.invert(green), blue))
                    if kind == "Specular":
                        red, green, blue = pixels.split()
                        # The Interior pack leaves AO at zero on its ORM maps. Use neutral AO.
                        if red.getextrema() == (0, 0):
                            pixels = Image.merge("RGB", (Image.new("L", pixels.size, 255), green, blue))
                    if kind == "BaseColor":
                        minimum, maximum = pixels.getchannel("A").getextrema()
                        if minimum < maximum:
                            cutout_textures.add(filename)
                    name = Path(filename).with_suffix(".png").name
                else:
                    color = (128, 128, 255) if kind == "Normal" else (255, 255, 0)
                    pixels = Image.new("RGB", (1, 1), color)
                    name = "Default" + kind + ".png"
                uri = "Textures/" + name
                pixels.save(output / uri)
                images = asset.setdefault("images", [])
                gltf_textures = asset.setdefault("textures", [])
                gltf_textures.append({"source": len(images)})
                images.append({"uri": uri})
                index = len(gltf_textures) - 1
                textures[kind, filename] = index
                return {"index": index}

            for material in asset["materials"]:
                files = sources[material["name"]]
                orm = convert_texture("Specular", files.get("Specular"))
                material["pbrMetallicRoughness"] = {
                    "baseColorTexture": convert_texture("BaseColor", files["BaseColor"]),
                    "metallicRoughnessTexture": orm,
                }
                material["normalTexture"] = convert_texture("Normal", files.get("Normal"))
                material["occlusionTexture"] = orm
                if files["BaseColor"] in cutout_textures:
                    material["alphaMode"] = "MASK"
                    material["alphaCutoff"] = 0.5
                set_bistro_sidedness(material)
                set_bistro_window_glass(material)
                if "Emissive" in files:
                    material["emissiveTexture"] = convert_texture("Emissive", files["Emissive"])
                    material["emissiveFactor"] = [1, 1, 1]
            set_interior_lamp_strength(asset, lamp_strength)
            gltf.write_text(json.dumps(asset, separators=(",", ":")), encoding="utf-8")
            (output / "LICENSE.txt").write_bytes(source.read(prefix + "LICENSE.txt"))
            credits = (
                "Amazon Lumberyard Bistro, Open Research Content Archive (ORCA), v5.2.\n"
                "Author: Amazon Lumberyard, 2017. CC BY 4.0. See LICENSE.txt.\n"
                "https://developer.nvidia.com/orca/amazon-lumberyard-bistro\n\n"
                f"DD_Engine conversion: {scene} FBX to glTF, static meshes grouped by material.\n"
                + ("Exterior scaled to match Interior; shared facade meshes and closed entrance leaves removed.\n" if scene == "Bistro" else "")
                + f"DDS converted to PNG and limited to {max_size} pixels on the longest edge.\n"
                "Normal map Y converted from DirectX to glTF convention.\n"
                "Empty AO channels filled with neutral white and textured cutouts exported as alpha masks.\n"
            )
            (output / "CREDITS.txt").write_text(credits, encoding="utf-8")
        # The Sandbox selects Bistro when this manifest exists.
        shutil.copytree(output, destination, ignore=shutil.ignore_patterns(gltf.name))
        shutil.copyfile(gltf, destination / gltf.name)


if __name__ == "__main__":
    if "--" in sys.argv:
        fbx, output = map(Path, sys.argv[sys.argv.index("--") + 1:])
        export_geometry(fbx, output)
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        source = parser.add_mutually_exclusive_group(required=True)
        source.add_argument("archive", type=Path, nargs="?")
        source.add_argument("--update-lamps", type=Path, metavar="GLTF",
                            help="Update interior lamp strength in a previously converted Bistro .gltf file.")
        parser.add_argument("--lamp-strength", type=float, default=64.0,
                            help="Interior emissive multiplier (1 restores the original intensity).")
        parser.add_argument("--blender", type=Path)
        parser.add_argument("--scene", choices=["Bistro", "BistroInterior", "BistroExterior", "BistroInterior_Wine"], default="Bistro")
        parser.add_argument("--output", type=Path, default=Path("assets/models/bistro/combined"))
        parser.add_argument("--max-texture-size", type=int, default=1024)
        args = parser.parse_args()
        if not math.isfinite(args.lamp_strength) or args.lamp_strength < 0:
            parser.error("Lamp strength must be finite and nonnegative.")
        if args.update_lamps:
            gltf = args.update_lamps
            asset = json.loads(gltf.read_text(encoding="utf-8"))
            count = set_interior_lamp_strength(asset, args.lamp_strength)
            if not count:
                parser.error("No Bistro interior lamp materials found.")
            with TemporaryDirectory(dir=gltf.parent) as work:
                updated = Path(work) / gltf.name
                updated.write_text(json.dumps(asset, separators=(",", ":")), encoding="utf-8")
                updated.replace(gltf)
            print(f"Updated {count} interior lamp materials in {gltf} to {args.lamp_strength:g}x.")
            sys.exit(0)
        if not args.blender:
            parser.error("Archive conversion requires --blender.")
        if args.output.exists() or args.max_texture_size < 1:
            parser.error("Specify a new output directory and a positive texture size.")
        args.output.parent.mkdir(parents=True, exist_ok=True)
        prepare_assets(args.archive.resolve(), args.blender, args.output.resolve(), args.max_texture_size, args.scene,
                       args.lamp_strength)
