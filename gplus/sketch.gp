# Sketch Pad - a G+ app. Pick a color, then drag on the paper to draw.
# App: Tools 1.0

colors = ["black", "darkgray", "red", "orange", "yellow", "green", "blue", "purple", "brown", "white"]
pen = "black"
size = 2
last = nothing
# the paper inside its sunken frame
px = 10
py = 50
pw = 500
ph = 320

function draw_toolbar()
    panel(0, 0, 520, 42)
    for i from 1 to length(colors)
        x = 8 + (i - 1) * 28
        field(x, 9, 24, 24, colors[i])
        if colors[i] = pen
            outline(x - 2, 7, 28, 28, "black")
        end
    end
    button(296, 8, 66, 26, "Thin", size = 1)
    button(366, 8, 66, 26, "Thick", size = 5)
    button(438, 8, 74, 26, "Clear")
end

function clear_paper()
    field(px - 2, py - 2, pw + 4, ph + 4)
end

window("Sketch Pad", 520, 380)
clear()
draw_toolbar()
clear_paper()

function on_paper(x, y)
    return inside(x, y, px + size, py + size, pw - 2 * size, ph - 2 * size)
end

when click(x, y)
    last = nothing
    if y < 42
        for i from 1 to length(colors)
            if inside(x, y, 8 + (i - 1) * 28, 9, 24, 24)
                pen = colors[i]
            end
        end
        if inside(x, y, 296, 8, 66, 26)
            size = 1
        else if inside(x, y, 366, 8, 66, 26)
            size = 5
        else if inside(x, y, 438, 8, 74, 26)
            clear_paper()
        end
        draw_toolbar()
    else if on_paper(x, y)
        circle(x, y, size, pen)
        last = [x, y]
    end
end

when drag(x, y)
    if on_paper(x, y)
        if last != nothing
            # a thick line is many dots along the way
            steps = max(abs(x - last[1]), abs(y - last[2]))
            for s from 1 to steps
                circle(last[1] + (x - last[1]) * s / steps, last[2] + (y - last[2]) * s / steps, size, pen)
            end
        end
        last = [x, y]
    else
        last = nothing
    end
end
