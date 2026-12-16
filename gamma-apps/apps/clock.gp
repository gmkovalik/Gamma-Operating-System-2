# Clock - a G+ app with hands that move. Uses sin() and cos() for the circle.
# App: Tools 1.0

cx = 130
cy = 130

function hand(angle, length, thick, color)
    x = cx + sin(angle) * length
    y = cy - cos(angle) * length
    for d from 0 - thick to thick
        line(cx + d, cy, x + d, y, color)
        line(cx, cy + d, x, y + d, color)
    end
end

function draw()
    clear()
    circle(cx, cy, 120, "white")
    circle(cx, cy, 118, "shadow")
    circle(cx, cy, 114, "white")
    for i from 1 to 12
        a = i * 30
        circle(cx + sin(a) * 100, cy - cos(a) * 100, 4, "black")
    end
    h = hour() % 12
    m = minute()
    s = second()
    hand(h * 30 + m / 2, 55, 2, "black")
    hand(m * 6 + s / 10, 85, 1, "black")
    hand(s * 6, 95, 0, "red")
    circle(cx, cy, 5, "red")
    time = text(hour()) + ":" + slice("0" + text(m), -2) + ":" + slice("0" + text(s), -2)
    field(cx - 70, 262, 140, 34)
    write(cx - textwidth(time, 2) / 2, 266, time, "black", 2)
end

window("Clock", 260, 308)
draw()
timer(1000)

when tick()
    draw()
end
