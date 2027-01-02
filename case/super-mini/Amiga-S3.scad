// iGotek case for the ESP32-S3 Super Mini, inspired by AmigaHID-Pico case_r7.
// Units are mm. USB faces +Y, the recessed ribbed edge faces -Y.

/* [Output] */
part = "assembly"; // [assembly,exploded,loaded,base,lid,plate,board,check]

/* [Headerless PCB] */
pcb_w = 18;
pcb_l = 23.5;
pcb_t = 1.6;
edge_gap = 0.25; // [0.15:0.05:0.4]
vertical_gap = 0.2; // [0.1:0.05:0.3]
button_x = 4.55;
button_inset = 8.75;
port_w = 13.6;
// Board preview only
usb_overhang = 1.65;

/* [Press fit] */
// Clearance per side of the tongues. Increase to loosen the lid.
fit_gap = 0.12; // [0.06:0.02:0.24]
// Projection of the tapered grip ribs on the base. Reduce for a looser fit.
projection = 0.24; // [0.18:0.01:0.24]

/* [Hidden] */
$fn=40;
eps=0.02;
shell="#dfd6c2";
seat=1.8;
chip_z=seat+pcb_t;
split=chip_z+vertical_gap;
top=9.6;
half=pcb_w/2+edge_gap;
X=half+2.45;
Y=pcb_l/2+1.8;
front=-pcb_l/2;
rear=pcb_l/2;
bevel=1.6;
hole_y=rear-button_inset;
tongue_x=half+0.86;
tongue_h=2.4;
assert(projection >= 0.18 && projection <= 0.24);
assert(pcb_w>=17.6 && pcb_w<=19 && pcb_l>=22 && pcb_l<=24.5);
assert(split>=3 && split<=4 && chip_z+3.6<7.6);
assert(port_w>=10 && port_w<pcb_w-2.6);
assert(hole_y-3*2.55>-Y+6 && hole_y+2*2.55<Y-2.5);
assert(button_x>2 && button_x<pcb_w/2-2);

module box(x0,x1,y0,y1,z0,z1) {
    translate([x0,y0,z0]) cube([x1-x0,y1-y0,z1-z0]);
}

// Rounded perimeter. The shallower bevel at the USB end keeps the port roof.
module section(z,inset=0,back=undef,r=1.4) {
    b=is_undef(back)?inset:back;
    translate([0,(inset-b)/2,z]) linear_extrude(eps)
        offset(r) square([2*(X-inset-r),2*Y-inset-b-2*r],center=true);
}
module port() {
    hull() for(x=[-1,1],z=[2.5,7.1])
        translate([x*(port_w/2-1),Y+1,z])
            rotate([90,0,0]) cylinder(r=1,h=4);
}

module mounts() {
    for(s=[-1,1], y=[-1,1])
        translate([s*tongue_x,y*pcb_l*0.31,split]) children();
}
module tongue(grip) {
    hull() {
        box(-0.6,0.6,-2,2,-eps,tongue_h-0.45);
        box(-0.3,0.3,-1.7,1.7,tongue_h-eps,tongue_h);
    }
    // Round off the leading end of each grip rib.
    if(grip) for(s=[-1,1]) translate([s*0.44,0,-eps]) {
        cylinder(r=0.32,h=1.7);
        translate([0,0,1.7-eps]) cylinder(r1=0.32,r2=0.04,h=0.35);
    }
}
module grip_ribs() {
    // The taper reaches full width just behind the socket chamfer.
    for (side = [-1, 1])
        translate([side * 0.44, 0, 0]) {
            root = 0.16 + projection;
            rotate_extrude()
                polygon([[0,-0.02], [root,-0.02], [root,0.4],
                         [0.31,1.65], [0,1.65]]);
        }
}

module base(grip=true) {
    difference() {
        union() {
            hull() {
                section(0,0.8,0.8,0.9);
                section(0.8-eps);
            }
            hull() { section(0.8-eps); section(split-0.2-eps); }
            hull() { section(split-0.2-eps); section(split-eps,0.2); }
            mounts() tongue(grip);
        }
        box(-half,half,front-edge_gap,rear+edge_gap,seat,split+1);
        // The two ledges support the board clear of the floor.
        box(-half+2,half-2,front-edge_gap,rear+edge_gap,1,split+1);
        port();
    }
    if(grip) mounts() grip_ribs();
}

// Blind front grooves continue down the 45 degree shoulder and the wall.
// The front band sits one step below the surrounding wall.
module wrap(x,w,d,roof=true) {
    cut=roof?d:0;
    translate([x,-Y,top]) rotate([90,0,90]) linear_extrude(w)
        polygon([[-1,-3.8],[d,-3.8],[d,-bevel],[bevel+d-cut,-cut],
                 [4.6,-cut],[4.6,1],[-1,1]]);
}
module stripes() {
    // Six transverse grooves, with two small probe holes in the fourth.
    for(i=[-3:2]) let(y=hole_y+2.55*i)
        box(-X+2.8,X-2.8,y-0.55,y+0.55,top-0.6,top+1);
    for(s=[-1,1]) translate([s*button_x,hole_y,split-1])
        cylinder(d=1.65,h=top);
    // Leave the rib tops flat on the print bed and recess the face.
    wrap(-X+2,2*X-4,0.4,false);
    for(i=[-3:3]) wrap(i*2.42-0.67,1.34,0.8);
}
module lid() {
    inner=pcb_w/2-1.1;
    difference() {
        union() {
            hull() { section(split,0.2); section(split+0.2-eps); }
            hull() { section(split+0.2-eps); section(top-bevel-eps); }
            hull() { section(top-bevel-eps); section(top-eps,bevel,0.8,0.8); }
        }
        // Side rails overlap the PCB edges to retain it when closed.
        box(-inner,inner,front-edge_gap,rear+edge_gap,split-1,7.6);
        port();
        mounts() {
            a=0.6+fit_gap;
            box(-a,a,-2.25,2.25,-1,tongue_h+0.3);
            hull() {
                box(-a-0.18,a+0.18,-2.43,2.43,-eps,0);
                box(-a,a,-2.25,2.25,0.26,0.28);
            }
        }
        stripes();
    }
}

// Simplified fit gauge, with switch locations estimated from the board layout.
module board() {
    color("#24272b") box(-pcb_w/2,pcb_w/2,front,rear,seat,chip_z);
    color("#afb3b6") difference() {
        hull() for(x=[-3.1,3.1],h=[1.4,1.9])
            translate([x,rear+usb_overhang,chip_z+h])
                rotate([90,0,0]) cylinder(r=1.4,h=5.7+usb_overhang);
        hull() for(x=[-3,3])
            translate([x,rear+usb_overhang+eps,chip_z+1.65])
                rotate([90,0,0]) cylinder(r=1.2,h=3);
    }
    color("#454547") box(-3.15,3.15,rear+usb_overhang-3.2,
                         rear+usb_overhang-0.4,chip_z+1.4,chip_z+1.9);
    color("#313135") translate([0,front+7.8,chip_z]) rotate(45)
        box(-3.5,3.5,-3.5,3.5,0,1.25);
    color("#c8b39f") box(-5.6,0.8,front+0.25,front+2.45,chip_z,chip_z+1.6);
    for(s=[-1,1]) {
        translate([s*button_x,rear-button_inset,chip_z]) {
            color("silver") box(-1.55,1.55,-1.25,1.25,0,1.4);
            color("#333333") cylinder(h=2,d=1.75);
        }
        for(i=[-4:4]) color("#ba9956")
            translate([s*7.62,(front+rear)/2+i*2.54,chip_z]) cylinder(d=1.6,h=0.03);
    }
    color("#efefdf") translate([5.85,front+5.45,chip_z]) box(-1,1,-1,1,0,1.1);
}

module print_lid() { translate([0,0,top]) rotate([180,0,0]) lid(); }
if(part=="base") color(shell) base();
else if(part=="lid") color(shell) print_lid();
else if(part=="plate") color(shell) {
    translate([0,-Y-2,0]) base();
    translate([0,Y+2,0]) print_lid();
}
else if(part=="board") board();
else if(part=="check") {
    // Empty for a nominal fit, excluding contacts and deliberate crush ribs.
    intersection() {
        base(false); lid();
        box(-X,X,-Y,Y,split+eps,top);
    }
    intersection() {
        union() {base(); lid();}
        board();
        box(-X,X,-Y,Y,seat+eps,top);
    }
}
else if(part=="assembly" || part=="exploded" || part=="loaded") {
    lift=part=="exploded"?7:0;
    color(shell) base();
    translate([0,0,lift]) board();
    if(part!="loaded") color(shell) translate([0,0,2*lift]) lid();
}
else assert(false,"Unknown part");
