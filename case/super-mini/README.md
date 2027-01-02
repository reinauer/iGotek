# iGotek case for the ESP32-S3 Super Mini

This two-piece case measures 23.4 × 27.1 × 9.6 mm. It fits an
18 × 23.5 × 1.6 mm board without pin headers. Measure the PCB without
the projecting USB-C socket.

![Assembled case with the ribbed front facing you](Amiga-S3-plain.jpg)

## Print

Download the [base](Amiga-S3-base.stl) and [lid](Amiga-S3-lid.stl).
Print both at 100% in the supplied orientations. The four clips on the
base point up. The striped face of the lid rests on the print bed.

For PLA, start with a 0.4 mm nozzle, 0.20 mm layers, three perimeters
and 20% infill. Leave supports off.

## Assemble

1. Place the board on the two ledges with the components facing up and
   the USB-C socket in the rear cutout.
2. Check that the board lies flat and the USB plug seats fully. Unplug
   the cable before closing the case.
3. Line up the four clips with the slots in the lid. Press the sides
   together evenly. If the lid binds, stop and lightly smooth the
   narrow ribs on the clips.

![Lid, board and base in assembly order](Amiga-S3-exploded.jpg)

With the USB-C socket pointing away from you, the left hole in the lid
gives access to BOOT and the right one to RESET. Check the alignment
before pressing either button with a blunt plastic probe.

![Rear of the case showing the USB-C opening](Amiga-S3-rear.jpg)

## Adjust the fit

Open [Amiga-S3.scad](Amiga-S3.scad) in OpenSCAD. The file is
self-contained. Set `part` to `base` or `lid`, render with F6 and
export the STL. Choose `plate` to export both pieces together.

- Set `pcb_w`, `pcb_l` and `pcb_t` to the measured board dimensions in mm.
- Set `button_x` to the distance from the centreline to either button
  and `button_inset` to the distance from the USB end of the PCB.
- Reduce `projection` to loosen the clips and reprint only the base.
  The tapered ribs on this base have yet to be tested in a physical print.
