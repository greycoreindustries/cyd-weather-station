// CYD weather - LOWEST-PROFILE side stylus clip for a 5.0 mm stylus (PETG).
// Print with the flat glue face DOWN on the bed, clips pointing up, no supports.
// Axes: X = along the stylus (40 mm), Y = across (fits the ~10 mm flat channel between the case ribs),
//       Z = out from the glue face (the case wall).
// The stylus cavity is cut almost to the glue face: only a thin 0.2 mm film (one layer) lies between
// the stylus and the case wall, so the stylus sits at the wall. Two glue rails flank the stylus.
width   = 9.0;    // glue area width (max 9.0; channel is ~10.0)
len     = 40.0;   // length
film    = 0.2;    // film left under the stylus (one 0.2 mm layer)
rail_h  = 1.0;    // height of the full-length glue rails beside the stylus
cav_d   = 5.2;    // cavity diameter (5.0 stylus + 0.2 clearance)
wall    = 1.2;    // arm radial thickness
beta    = 62;     // tip angle from the outward axis (deg): mouth = cav_d*sin(beta) = 4.59
clip_l  = 10.0;   // length of each C-clip
clip_x  = [3.0, 27.0];
$fn = 128;

r  = cav_d/2;
R  = r + wall;
vc = film + r;                 // cavity centre height above the glue face
mouth = cav_d*sin(beta);

module plan2d() { rc = 1.5;
  hull() for (x=[rc, len-rc], y=[rc, width-rc]) translate([x,y]) circle(rc, $fn=32);
}
module cavity() translate([0,vc]) circle(r);
module rails_profile() difference() {
  translate([-width/2,0]) square([width, rail_h]);
  cavity();
}
module clip_profile() { big = 20;
  difference() {
    union() {
      translate([0,vc]) circle(R);
      translate([-R,0]) square([2*R, vc]);
      translate([-width/2,0]) square([width, rail_h]);
    }
    cavity();
    translate([0,vc]) polygon([[0,0],
        [big*sin(beta),  big*cos(beta)], [big*sin(beta), big],
        [-big*sin(beta), big],           [-big*sin(beta), big*cos(beta)]]);
    translate([-big,-big]) square([2*big, big]);
  }
}
module ext(l) rotate([90,0,90]) linear_extrude(height=l) children();

intersection() {
  linear_extrude(height=20) plan2d();
  union() {
    translate([0,width/2,0]) ext(len) rails_profile();
    for (x = clip_x) translate([x,width/2,0]) ext(clip_l) clip_profile();
  }
}
echo(str("mouth=",mouth," body width=",2*R," centre height=",vc," tip outer v=",vc+R*cos(beta)));
