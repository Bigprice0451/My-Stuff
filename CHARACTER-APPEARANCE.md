# Chloe appearance and skin

In Photo Studio, open **Character** and select **Nude Chloe** to change the active player. The independent **Breast and glute physics** checkbox also works with the original outfit. Both choices default to off. The appearance checkbox becomes available after the renderer encounters the paired player assets.

When Nude Chloe is active, **Keep shoes on** starts enabled. Clear it to reveal both bare feet. The preference is stored in `[Character] KeepShoesOn`. Each retail boot LOD uses its original mesh and animation. A cropped leg index list ends inside the boot cuff and shares the bare legs' vertex buffers, joint weights and material. Earlier actor packages without this part leave the shoe control disabled.

The private character build uses the Lost Legacy Genesis 9 Chloe head and skin, the RKS Emmy body and both Golden Palace geoshells. The current body adds Lila's Mass Body (42.85715%), Glute Crease (100%), Glute Depth Lower (62.36722%) and Glute Depth Upper (40%) to Emmy. Genesis 9 Breasts Small is dialed to 15%. Use the FBX and DUF from the same saved figure to rebuild. The character has a dedicated native head PAK and body PAK. The original eyes, lashes, teeth, hair and scalp-fix remain shared. The renderer chooses between the two sets of submeshes when it submits the player's visibility mask.

## Materials

The original face uses its retail expression material. Every fitted surface, including the two neck rings and both leg variants, uses Chloe's retail exposed-arm skin shader. The shirt and face shaders both enable animated wrinkle normals and wrinkle occlusion. The body package includes a garment wrinkle atlas. Zeroing the facial expression masks leaves those inputs active. The exposed-arm shader has no wrinkle sampler or wrinkle option. It supplies skin, wetness, mud, dirt and damage layers.

The fitted neck rings are in the body PAK. Their inner edge follows the original face UVs and joint weights. Their outer edge meets the fitted torso. Both sides of the outer join use the same shader. The face stores the normal that directs highlights in a separate texture from its ambient normal. `author_exposed_skin.py` puts the highlight normal in the green and blue channels expected by the exposed-arm shader, with occlusion in red. It samples the circumference four times per millimetre and fits the neighboring torso texels to the retail neck pigment and lighting direction. The correction tapers into adjacent texels.

`bake_retail_arms.py` projects the two uncovered retail arm meshes onto the fitted arm UVs. Each correspondence samples the clean and worn color, occlusion, surface normal, specular and sweat maps. The projection rejects distant or back-facing donors and fades out under the stock sleeve. The packer transfers native elbow deformation weights through the same triangle correspondences. The fitted arm keeps its own joint weights outside that elbow region.

For areas covered by the retail outfit, `author_skin.py` combines the fitted skin's broad pigment and relief with registered pigment and pore detail sampled from uncovered retail forearm skin. The source cheek establishes the complexion. Pigment and pore detail fade between three rest-space projections according to the surface normal. Tangent-space relief rotates with the fitted surface. The retail swatch is low-pass filtered and contributes 20% of its variation outside directly matched regions. Exposed skin also receives a subtle layer of retail sweat and specular detail sampled in rest-pose space, which keeps mirrored UV islands from duplicating the same droplet clusters. The chest and pelvis retain localized anatomical coloring, while the graft keeps its own lining and rim. The shoulder occlusion comes from the fitted figure. Color on the arms, torso and legs uses BC7 compression to preserve small gradients.

The final complexion applies one small CIELAB chroma shift derived from Chloe’s retail cheek and neck. It preserves lightness and the relative pigment between adjacent skin regions. The neck bake retains fine wetness and specular detail where original neck geometry covers the fitted surface, and fades the projection as the surfaces diverge.

Each texture binding stores a descriptor pointer and a separate integer renderer index. The verifier checks that both select the same texture. A mismatch can load the expected image in an asset inspector while displaying the wrong detail in the game. The archive stores compressed rows at a 256-byte pitch and starts each mip at a 512-byte boundary. The verifier reads each row through that layout and compares it to the corresponding DDS blocks.

The color and normal maps use the DAZ UV layout. For the dynamic interaction textures, vertex stream 11 uses Chloeâ€™s retail actor-space layout. The builder fits the stock projection and transfers its local deviations around the shoulders and arms. This lets the engine address the same body area across the face, neck, torso and limbs. The native shader exposes both `g_tWetMask` and `g_tMudMask`. Static coverage on each surface determines where those inputs appear. Mud uses a broad, asymmetric contact pattern with smaller directional streaks. Dry dirt uses a separate finer residue mask. Both are evaluated in rest-pose metres across material and graft boundaries. The game supplies contact and accumulation over time. Lost Legacy has its own decal definitions, mud-climb and wetness controllers in `dc1.psarc`. The reference game packages its mud interaction separately. No reference-game binaries or character textures are required by this build.

The authoring process constrains the collar to the original face masks, bakes short-range occlusion on the fitted body, and converts tangent-space normals to the game's convention. It flattens the graft's two shells in the order specified by their saved push offsets, including cutout opacity and the different UV layout of each layer. This keeps the shells' detail on the same material that receives sweat and mud.

The graft bake reads the UHS cavity atlases and exterior pigment and normal maps from `assets/characters/skin_detail`. Each lining samples the base and both fitted shell UV layouts in opacity order. The combined mask attenuates direct light in linear color. The rim retains the original pigment, and the exterior multiplies the body paint by the UHS detail and adds normal relief on both sides of the graft join. The bake rejects a mask that misses the deep wall or the lit rim.

## Private build

The scripts are under `tools/character`. They require Blender 5.0, Python 3.11, NumPy, SciPy, OpenCV, Pillow and DirectXTex texconv. Source inputs include the DAZ 4.24 scene and its FBX, retail character PAKs, their extracted textures, and the stock head and body FBX exports with the base skeleton. Keep the commercial assets in the local DAZ libraries. The scripts operate on separate build outputs.

To prepare the Lila shape from the existing Chloe/Emmy scene, run `python -B prepare_body_morphs.py <Chloe.duf> <Lila.duf> <Genesis9-library-root> <new-output.duf>` from `tools/character`. The command reads the two private inputs and their installed morph definitions. Open the new scene in DAZ Studio 4.24 and export its matching FBX using your welded character export settings. The default breast dial is 0.15. Use `--breasts-small 0` for a control export.

Run the following in PowerShell from `tools/character`. Set the paths at the top to your own private inputs.

```powershell
$out = 'D:\ChloeWork'
$retail = 'D:\ChloeInput\Original PAKs'
$textures = 'D:\ChloeInput\Textures'
$duf = 'D:\ChloeInput\Chloe LL - Emmy and Golden Palace.duf'
$fbx = 'D:\ChloeInput\Chloe LL - Emmy and Golden Palace.fbx'
$stockBody = 'D:\ChloeInput\stock-bind.fbx'
$stockHead = 'D:\ChloeInput\stock-head-bind.fbx'
$blender = 'C:\Program Files\Blender Foundation\Blender 5.0\blender.exe'
$texconv = 'D:\Tools\texconv.exe'
$uhsDetail = 'C:/Godot Engine/Projects/Ultimate Harem Simulator/assets/characters/skin_detail'
$libraries = @('--library','D:\DAZ\Lost Legacy Product','--library','D:\DAZ\Main Library','--library','D:\DAZ\Golden Palace Library')
$rig = Join-Path $out 'Chloe-game.fbx'
$streams = Join-Path $out 'game-streams'
$masks = Join-Path $out 'skin-1024'
$physical = Join-Path $masks 'physical'
New-Item -ItemType Directory -Force $out | Out-Null
python -B materials/read_joints.py "$retail/chloe-base.pak" "$out/joints.json"
python -B materials/pak_material.py "$retail/chloe-head.pak" head "$out/face.json"
& $blender -b --factory-startup --python-exit-code 1 -P materials/export_surface.py -- $fbx "$out/source-surface.npz"
& $blender -b --factory-startup --python-exit-code 1 -P retarget.py -- $fbx $stockBody $stockHead $rig "$out/game-rig.json"
python -B materials/bake_skin.py "$out/source-surface.npz" "$out/face.json" $textures $masks
& $blender -b --factory-startup --python-exit-code 1 -P export_game_skin.py -- $rig "$out/joints.json" "$masks/body-mask-bindings.json" $streams
python -B materials/bake_skin.py "$out/source-surface.npz" "$out/face.json" $textures $masks --game-surface "$streams/lighting-surface.npz"
python -B materials/compile_masks.py $masks $texconv
python -B materials/verify_seams.py "$out/source-surface.npz" "$out/face.json" $textures $masks "$out/seams.json"
python -B materials/compile_skin.py $duf $streams $masks $texconv $physical --uhs-detail $uhsDetail @libraries
$authored = Join-Path $out 'retail-skin'
$armBake = Join-Path $out 'retail-arm-bake.npz'
python -B materials/bake_retail_arms.py "$retail/chloe.pak" $textures "$streams/Arms.npz" $armBake
if ($LASTEXITCODE) { throw "Could not project retail arms" }
python -B materials/author_skin.py $retail $textures $streams "$physical/skin-inputs.json" $texconv $authored --retail-arms $armBake --uhs-detail $uhsDetail --source-surface "$out/source-surface.npz"
if ($LASTEXITCODE) { throw "Could not author retail skin" }
$exposed = Join-Path $out 'exposed-skin'
python -B materials/author_exposed_skin.py "$authored/skin-inputs.json" "$retail/chloe-head.pak" $textures $streams $texconv $exposed
if ($LASTEXITCODE) { throw "Could not adapt materials to exposed skin" }
foreach ($file in 'chloe.pak','chloe-head.pak') {
    $options = @()
    if ($file -eq 'chloe-head.pak') { $options = @('--head') }
    python -B materials/build_appearance.py "$retail/$file" $streams "$exposed/skin-inputs.json" "$out/native/$file" @options
    if ($LASTEXITCODE) { throw "Could not build $file" }
    python -B materials/verify_appearance.py "$retail/$file" "$out/native/$file" "$streams/streams.json" "$exposed/skin-inputs.json" "$out/$file.checks.json"
    if ($LASTEXITCODE) { throw "Could not verify $file" }
}
python -B materials/verify_complexion.py "$out/source-surface.npz" "$out/face.json" $textures "$authored/skin-inputs.json" "$out/neck-check.json" --head "$retail/chloe-head.pak" --streams $streams --physical "$physical/skin-inputs.json"
python -B materials/verify_skin_transfer.py "$out/native" $textures "$exposed/skin-inputs.json" $armBake "$out/transfer-check.json"
if ($LASTEXITCODE) { throw "Skin transfer failed" }
python -B ../chloe_actor_archive.py 'D:\ChloeInput\actor77.psarc' "$out/native" "$out/install/actor77.psarc"
```

The final archive builder keeps 3,121 other entries intact and verifies each stored byte range. Keep an existing verified retail archive available for restoration. The installed member belongs under `Uncharted4_data/build/pc/thelostlegacy/actor77.psarc`. The corresponding archive under `uncharted4` belongs to the other game in the collection.

## Verification

The PAK verifier checks shader controls, texture identities and the compressed payload at every mip level, ownership of retail submesh streams, normalized joint weights and each LOD reference. The complexion verifier also measures how much the final outer-shoulder occlusion differs from the fitted bake and checks that dirt and mud have distinct maps. The seam test compares the decoded body coverage maps against the retail face at every shared UV boundary sample.

The transfer check reads the final packed streams and decoded textures. It checks identical joint weights and samples both neck boundaries at one-millimetre intervals, reporting clean and worn pigment and lighting error separately for each side. The package verifier rejects any wrinkle sampler or wrinkle shader option on the fitted skin. It measures the angular difference in the direction light sees at the neck, the weather-UV discontinuity and the fitted elbow color against its retail donor. Rebuild the projected arm atlas whenever the fitted mesh, pose, UVs or donor textures change.

Character visibility initializes before the optional free camera. If the menu reports that the model is loading, the appearance control still accepts a selection. A failed geometry read is retried when the renderer next visits that LOD. Auxiliary passes intersect the selected outfit with their own visibility mask. Check both outfits after a reload and inspect the chest and knees in sunlight and water. ReShade's log records character adapter startup separately from camera errors.

In a live scene, compare both appearances under the same light. Check dry skin, sprinting, mud exposure, water contact, facial expressions, close-up camera movement, and an enter/exit from Photo Mode. Check breast and glute motion while walking, stopping and switching the appearance. In Photo Studio test moving and rotating Chloe with the Queen's Ruby Bracelet equipped.
