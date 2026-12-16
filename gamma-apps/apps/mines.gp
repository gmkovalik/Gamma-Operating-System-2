# Mines - open every square that has no mine. A number tells how many mines touch that square.
# App: Games 1.0
# Press F or the Flag button to switch between opening squares and marking them.

names = ["Small", "Medium", "Large"]
sizes = [[9, 9, 10], [16, 14, 36], [26, 17, 80]]
level = 1
cols = 9
rows = 9
mines = 10
mine = []
open_square = []
flag = []
near = []
laid = false
over = ""
flagging = false
opened = 0
began = 0
seconds = 0
cell = 26
left = 10
top = 48
inks = ["blue", "darkgreen", "red", "darkblue", "darkred", "teal", "black", "gray"]

function neighbors(i)
    found = []
    col = (i - 1) % cols
    row = (i - 1 - col) / cols
    for r from max(row - 1, 0) to min(row + 1, rows - 1)
        for c from max(col - 1, 0) to min(col + 1, cols - 1)
            if r != row or c != col
                add r * cols + c + 1 to found
            end
        end
    end
    return found
end

function start()
    cols = sizes[level][1]
    rows = sizes[level][2]
    mines = sizes[level][3]
    mine = []
    open_square = []
    flag = []
    near = []
    repeat cols * rows times
        add false to mine
        add false to open_square
        add false to flag
        add 0 to near
    end
    laid = false
    over = ""
    flagging = false
    opened = 0
    seconds = 0
    window("Mines", max(cols * cell + 20, 366), rows * cell + top + 10)
    draw()
end

# The mines are laid after the first click, so the first click is always safe.
function lay_mines(safe)
    keep = neighbors(safe)
    add safe to keep
    left_over = mines
    while left_over > 0
        i = random(1, cols * rows)
        if not mine[i] and not contains(keep, i)
            mine[i] = true
            left_over = left_over - 1
            for each n in neighbors(i)
                near[n] = near[n] + 1
            end
        end
    end
    laid = true
    began = time()
end

function open_from(first)
    waiting = [first]
    while length(waiting) > 0
        i = waiting[length(waiting)]
        remove length(waiting) from waiting
        if not open_square[i] and not flag[i]
            open_square[i] = true
            opened = opened + 1
            draw_square(i)
            if near[i] = 0
                for each n in neighbors(i)
                    if not open_square[n]
                        add n to waiting
                    end
                end
            end
        end
    end
end

function draw_square(i)
    col = (i - 1) % cols
    x = left + col * cell
    y = top + (i - 1 - col) / cols * cell
    if open_square[i]
        box(x, y, cell, cell, "lightgray")
        outline(x, y, cell, cell, "gray")
        if near[i] > 0
            write(x + 9, y + 4, near[i], inks[near[i]])
        end
        return
    end
    panel(x, y, cell, cell)
    if over != "" and mine[i]
        circle(x + 13, y + 13, 6, "black")
        box(x + 10, y + 10, 3, 3, "white")
    end
    if flag[i]
        box(x + 12, y + 6, 2, 14, "black")
        box(x + 6, y + 6, 7, 7, "red")
        if over != "" and not mine[i]
            line(x + 4, y + 4, x + 21, y + 21, "black")
            line(x + 21, y + 4, x + 4, y + 21, "black")
        end
    end
end

function draw_top()
    used = 0
    for each f in flag
        if f
            used = used + 1
        end
    end
    words = (mines - used) + " left    " + seconds + " s"
    if over != ""
        words = over + "    " + seconds + " s"
    end
    field(10, 9, 150, 28, "face")
    write(18, 15, words, "black")
    button(168, 9, 56, 28, "Flag", flagging)
    button(230, 9, 56, 28, "New")
    button(292, 9, 64, 28, names[level])
end

function draw()
    clear()
    draw_top()
    field(left - 2, top - 2, cols * cell + 4, rows * cell + 4)
    for i from 1 to cols * rows
        draw_square(i)
    end
end

function finish(words)
    over = words
    draw()
end

start()
timer(500)

when click(x, y)
    if inside(x, y, 168, 9, 56, 28)
        flagging = not flagging
        draw_top()
    else if inside(x, y, 230, 9, 56, 28)
        start()
    else if inside(x, y, 292, 9, 64, 28)
        level = level % 3 + 1
        start()
    else if over = "" and inside(x, y, left, top, cols * cell, rows * cell)
        col = (x - left - (x - left) % cell) / cell
        row = (y - top - (y - top) % cell) / cell
        i = row * cols + col + 1
        if flagging
            if not open_square[i]
                flag[i] = not flag[i]
                draw_square(i)
                draw_top()
            end
            return
        else if flag[i]
            return
        end
        if not laid
            lay_mines(i)
        end
        if mine[i]
            finish("Boom!")
            return
        end
        open_from(i)
        if opened = cols * rows - mines
            finish("You win!")
        end
    end
end

when key(k)
    if k = "f"
        flagging = not flagging
        draw_top()
    else if k = "n"
        start()
    end
end

when tick()
    if laid and over = ""
        seconds = round((time() - began) / 1000)
        draw_top()
    end
end
