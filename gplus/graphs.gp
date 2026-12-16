# Graphs - draws formulas with x in them, like x^2 - 3 or 2 * sin(x).
# App: Tools 1.0
# Click a formula to change it, then press Enter. Click the picture to read a point.

use "kit.gp"
use "formulas.gp"

formulas = ["sin(x) * 3", "x^2 / 4 - 4", ""]
colors = ["blue", "darkred", "darkgreen"]
problems = ["", "", ""]
chosen = 1
x_now = 0
center_x = 0
center_y = 0
span = 20
spans = [2, 5, 10, 20, 50, 100, 200, 500, 1000]
left = 10
top = 112
wide = 600
tall = 400
point = "Click the picture to read a point."

function named_value(name)
    if name = "x"
        return x_now
    else if name = "pi"
        return 3.1416
    else if name = "e"
        return 2.7183
    end
    error("has an unknown " + name)
end

function named_range(first, last)
    error("cannot use ranges")
end

function screen_x(x)
    return left + wide / 2 + (x - center_x) * wide / span
end

function screen_y(y)
    return top + tall / 2 - (y - center_y) * wide / span
end

function graph_x(px)
    return center_x + (px - left - wide / 2) * span / wide
end

function graph_y(py)
    return center_y - (py - top - tall / 2) * span / wide
end

function spacing()
    for each gap in [0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200]
        if span / gap <= 14
            return gap
        end
    end
    return 100
end

function draw_grid()
    box(left, top, wide, tall, "white")
    gap = spacing()
    at = round(graph_x(left) / gap) * gap
    while screen_x(at) < left + wide
        px = screen_x(at)
        if px >= left
            color = "#DDE3EA"
            if at = 0
                color = "gray"
            end
            line(px, top, px, top + tall - 1, color)
            if px < left + wide - 30
                write(px + 3, min(max(screen_y(0), top), top + tall - 20), at, "gray")
            end
        end
        at = at + gap
    end
    at = round(graph_y(top + tall) / gap) * gap
    while screen_y(at) >= top
        py = screen_y(at)
        if py < top + tall
            color = "#DDE3EA"
            if at = 0
                color = "gray"
            end
            line(left, py, left + wide - 1, py, color)
            if at != 0 and py > top + 14 and py < top + tall - 16
                write(min(max(screen_x(0), left) + 3, left + wide - 40), py - 16, at, "gray")
            end
        end
        at = at + gap
    end
end

# Draws a piece of the curve and leaves out what is above or below the picture.
function draw_piece(x1, y1, x2, y2, color)
    low = top + 1
    high = top + tall - 3
    if (y1 < low and y2 < low) or (y1 > high and y2 > high)
        return
    end
    if y1 < low or y1 > high
        edge = min(max(y1, low), high)
        x1 = x1 + (x2 - x1) * (edge - y1) / (y2 - y1)
        y1 = edge
    end
    if y2 < low or y2 > high
        edge = min(max(y2, low), high)
        x2 = x1 + (x2 - x1) * (edge - y1) / (y2 - y1)
        y2 = edge
    end
    line(x1, y1, x2, y2, color)
    line(x1, y1 + 1, x2, y2 + 1, color)
end

function draw_curve(i)
    problems[i] = ""
    if trim(formulas[i]) = ""
        return
    end
    drawn = false
    before = nothing
    for px from left to left + wide - 2 step 2
        x_now = graph_x(px)
        try
            y = work_out(formulas[i])
            py = min(max(screen_y(need_number(y)), top - 100000), top + tall + 100000)
            if before != nothing
                if abs(py - before) < tall * 3
                    draw_piece(px - 2, before, px, py, colors[i])
                end
            end
            before = py
            drawn = true
        catch problem
            before = nothing
            problems[i] = problem
        end
    end
    if drawn
        problems[i] = ""
    end
end

function draw_fields()
    box(0, 0, wide + 20, top - 6, "face")
    for i from 1 to 3
        y = 8 + (i - 1) * 32
        field(left, y, 330, 26)
        box(left + 6, y + 7, 12, 12, colors[i])
        words = formulas[i]
        if i = chosen
            words = words + "_"
        end
        write(left + 26, y + 5, "y = " + words, "black")
        if problems[i] != ""
            write(left + 340, y + 5, "The formula " + problems[i] + ".", "red")
        end
    end
end

function draw_bottom()
    y = top + tall + 8
    box(0, y - 2, wide + 20, 34, "face")
    button(left, y, 80, 26, "Closer")
    button(left + 86, y, 80, 26, "Further")
    button(left + 172, y, 80, 26, "Middle")
    write(left + 266, y + 5, point, "darkgray")
end

function draw()
    field(left - 2, top - 2, wide + 4, tall + 4)
    draw_grid()
    for i from 1 to 3
        draw_curve(i)
    end
    draw_fields()
    draw_bottom()
end

function zoom(way)
    i = min(max(find(spans, span) + way, 1), length(spans))
    span = spans[i]
    draw()
end

window("Graphs", wide + 20, top + tall + 42)
clear()
draw()

when click(x, y)
    if inside(x, y, left, 8, 600, 96)
        chosen = min((y - 8 - (y - 8) % 32) / 32 + 1, 3)
        draw_fields()
    else if inside(x, y, left, top + tall + 8, 80, 26)
        zoom(-1)
    else if inside(x, y, left + 86, top + tall + 8, 80, 26)
        zoom(1)
    else if inside(x, y, left + 172, top + tall + 8, 80, 26)
        center_x = 0
        center_y = 0
        span = 20
        draw()
    else if inside(x, y, left, top, wide, tall)
        point = "x = " + round(graph_x(x) * 100) / 100 + "   y = " + round(graph_y(y) * 100) / 100
        draw_bottom()
    end
end

when key(k)
    if k = "enter"
        draw()
    else if k = "tab"
        chosen = chosen % 3 + 1
        draw_fields()
    else if k = "left"
        center_x = center_x - span / 10
        draw()
    else if k = "right"
        center_x = center_x + span / 10
        draw()
    else if k = "up"
        center_y = center_y + span / 10
        draw()
    else if k = "down"
        center_y = center_y - span / 10
        draw()
    else
        formulas[chosen] = type_into(formulas[chosen], k, 36)
        draw_fields()
    end
end
