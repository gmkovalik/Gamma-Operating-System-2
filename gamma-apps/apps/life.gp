# Life - cells that live and die by simple rules. Draw some, press Go, and watch what they do.
# App: Games 1.0
# A cell lives on with 2 or 3 neighbors. An empty place with exactly 3 neighbors comes alive.

COLS = 48
ROWS = 32
cell = 12
alive = {}
going = false
steps_done = 0
drawing = true

function draw_cell(i, on)
    col = i % COLS
    color = "#1B2028"
    if on
        color = "#8FD06A"
    end
    box(10 + col * cell, 46 + (i - col) / COLS * cell, cell - 1, cell - 1, color)
end

function draw_top()
    box(0, 0, COLS * cell + 20, 44, "face")
    label = "Go"
    if going
        label = "Stop"
    end
    button(10, 9, 70, 28, label)
    button(86, 9, 70, 28, "One step")
    button(162, 9, 70, 28, "Clear")
    button(238, 9, 80, 28, "Surprise")
    write(332, 15, length(alive) + " alive after " + steps_done + " steps", "darkgray")
end

function draw()
    clear()
    draw_top()
    box(9, 45, COLS * cell + 1, ROWS * cell + 1, "black")
    for i from 0 to COLS * ROWS - 1
        draw_cell(i, has(alive, i))
    end
end

# Counts neighbors only around living cells, so an almost empty field is quick.
function step_once()
    near = {}
    for each name in alive
        i = number(name)
        col = i % COLS
        row = (i - col) / COLS
        for r from row - 1 to row + 1
            for c from col - 1 to col + 1
                if r != row or c != col
                    j = text(r % ROWS * COLS + c % COLS)
                    if has(near, j)
                        near[j] = near[j] + 1
                    else
                        near[j] = 1
                    end
                end
            end
        end
    end
    after = {}
    for each name in near
        if near[name] = 3 or (near[name] = 2 and has(alive, name))
            after[name] = true
            if not has(alive, name)
                draw_cell(number(name), true)
            end
        end
    end
    for each name in alive
        if not has(after, name)
            draw_cell(number(name), false)
        end
    end
    alive = after
    steps_done = steps_done + 1
    draw_top()
end

function change(x, y, on)
    if not inside(x, y, 10, 46, COLS * cell, ROWS * cell)
        return
    end
    col = (x - 10 - (x - 10) % cell) / cell
    row = (y - 46 - (y - 46) % cell) / cell
    i = row * COLS + col
    if on
        alive[text(i)] = true
    else
        kept = {}
        for each name in alive
            if number(name) != i
                kept[name] = true
            end
        end
        alive = kept
    end
    draw_cell(i, on)
end

function surprise()
    alive = {}
    steps_done = 0
    repeat 260 times
        alive[text(random(8, ROWS - 9) * COLS + random(10, COLS - 11))] = true
    end
    draw()
end

window("Life", COLS * cell + 20, ROWS * cell + 56)
surprise()

when click(x, y)
    if inside(x, y, 10, 9, 70, 28)
        going = not going
        timer(0)
        if going
            timer(120)
        end
        draw_top()
    else if inside(x, y, 86, 9, 70, 28)
        step_once()
    else if inside(x, y, 162, 9, 70, 28)
        alive = {}
        steps_done = 0
        draw()
    else if inside(x, y, 238, 9, 80, 28)
        surprise()
    else if inside(x, y, 10, 46, COLS * cell, ROWS * cell)
        col = (x - 10 - (x - 10) % cell) / cell
        row = (y - 46 - (y - 46) % cell) / cell
        drawing = not has(alive, row * COLS + col)
        change(x, y, drawing)
        draw_top()
    end
end

when drag(x, y)
    change(x, y, drawing)
end

when key(k)
    if k = "space"
        step_once()
    end
end

when tick()
    if going
        step_once()
    end
end
