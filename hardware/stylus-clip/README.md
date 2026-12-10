# CYD stylus clip (PETG)

A low-profile PETG snap clip for the 5 mm Nintendo DS-style stylus that comes with the CYD. It is superglued to the side of the **"ESP32 CYD 2.8" Case with GPS Module" by Alpi**, sitting in the flat channel between the two long-side ribs.

**Fit confirmed by the owner on Dec 9, 2026.**

![Clip on the case between the ribs, with the stylus as a blue cylinder](preview_on_case_3d_main_b.png)
![Clip with the stylus](preview_iso_with_stylus.png)

## Files

| File | What it is |
|---|---|
| `cyd_stylus_clip.stl` | Binary STL of the clip. Print this. |
| `cyd_stylus_clip.3mf` | Plain 3MF of the same clip. |
| `stylus_clip.scad` | OpenSCAD source. Edit `beta` to tune the snap (see below). |

## Dimensions

- Glue face: **40 × 9 mm** (flat, all of it is glued)
- Overall: **40 × 9 × 4.58 mm**
- Cavity: 5.2 mm diameter, so a 5.0 mm stylus has 0.1 mm of radial clearance
- A **0.2 mm film** (one print layer) sits under the stylus, between it and the case wall
- Two C-clips, 10 mm each, with open ends
- The flat channel between the case ribs is about 10 mm wide, so the 9 mm glue face leaves about 0.5 mm of spare room on each side. Centre it.

## Print

- **Glue face down** on the bed, clips pointing up. **No supports.**
- PETG, 0.4 mm nozzle, **0.2 mm first layer**. The film under the stylus is the first layer, so a thicker first layer makes the floor thicker.
- 3+ perimeters. Use elephant-foot compensation so the 9 mm glue face doesn't widen.
- The 0.2 mm film is thin, so keep the part flat until it is glued.

## Fit and tuning

- `beta` in `stylus_clip.scad` sets the mouth opening. The default is 62°, which gives a 4.59 mm mouth.
- **Too tight:** raise `beta` to **64°** (4.67 mm mouth).
- **Too loose:** lower `beta` to **60°** (4.50 mm mouth).
- Snap the stylus in from the side. Its lip stays outside the clip, so don't try to push the lip through.

## Gluing

Sand the glue face (200–400 grit), wipe it with isopropyl alcohol, apply gel CA, and press for about a minute.
