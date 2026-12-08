extends SceneTree
# Run from a temporary empty project with the original UHS solver copied beside this script.
const Solver = preload("res://secondary_motion_solver.gd")
func _initialize() -> void:
    var solver = Solver.new()
    var out = FileAccess.open("res://samples.txt",FileAccess.WRITE)
    var time := 0.0
    for frame in 360:
        var dt: float = [1.0/30.0,1.0/60.0,1.0/144.0][frame % 3]
        time += dt
        var on := frame < 170 or frame >= 181
        var anchors := {}
        for i in 4:
            var step := sin(time*11.0 + i*0.45)
            var x := (0.08 if i%2==0 else -0.08) + step*0.006
            var y := (1.3 if i<2 else 0.93) + step*0.028
            var z := time*0.4 + (4.0 if frame>=230 else 0.0)
            anchors[Solver.REGION_NAMES[i]]=Vector3(x,y,z)
        if not on:
            solver.reset()
        var expected = solver.advance(anchors,0.0,dt) if on else solver.offsets()
        var fields := PackedStringArray([str(int(on)),str([30,60,144][frame % 3])])
        for values: Dictionary in [anchors,expected]:
            for region in Solver.REGION_NAMES:
                var v: Vector3 = values[region]
                fields.append("%.12f %.12f %.12f" % [v.x,v.y,v.z])
        out.store_line(" ".join(fields))
    out.close()
    quit(0)


