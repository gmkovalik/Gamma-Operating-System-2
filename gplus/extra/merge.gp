# Merge - slide the numbers with the arrow keys. Two equal ones melt into one. Can you reach 2048?
# App: Games 1.0

grid = []
score = 0
best = 0
over = false
file_name = "merge.txt"
colors = ["#E9E1D4", "#E4D3B8", "#E5B285", "#E09562", "#DD7A5C", "#D65B3C", "#DFC567", "#DCBD4B", "#D8B433", "#C99A1F", "#4A6FB5", "#2B4C8C"]

function empty_cells()
    found = []
    for i from 1 to 16
        if grid[i] = 0
            add i to found
        end
    end
    return found
end

function new_number()
    free = empty_cells()
    if length(free) = 0
        return
    end
    value = 1
    if random(1, 10) = 1
        value = 2
    end
    grid[free[random(1, length(free))]] = value
end

# Pushes four cells together towards the first one, and gives back the new four.
function push(four)
    out = []
    for each v in four
        if v > 0
            joined = false
            if length(out) > 0
                joined = out[length(out)] = v
            end
            if joined
                out[length(out)] = v + 0.5
            else
                add v to out
            end
        end
    end
    for i from 1 to length(out)
        if out[i] % 1 != 0
            out[i] = out[i] + 0.5
            points = 1
            repeat out[i] times
                points = points * 2
            end
            score = score + points
        end
    end
    while length(out) < 4
        add 0 to out
    end
    return out
end

# The four places of one row or column, starting where the numbers are pushed to.
function lane(way, n)
    places = []
    for i from 0 to 3
        if way = "left"
            add n * 4 + i + 1 to places
        else if way = "right"
            add n * 4 + 4 - i to places
        else if way = "up"
            add i * 4 + n + 1 to places
        else
            add (3 - i) * 4 + n + 1 to places
        end
    end
    return places
end

function slide(way)
    moved = false
    for n from 0 to 3
        places = lane(way, n)
        four = []
        for each p in places
            add grid[p] to four
        end
        after = push(four)
        for i from 1 to 4
            if grid[places[i]] != after[i]
                moved = true
            end
            grid[places[i]] = after[i]
        end
    end
    return moved
end

function stuck()
    if length(empty_cells()) > 0
        return false
    end
    for i from 1 to 16
        if i % 4 != 0
            if grid[i] = grid[i + 1]
                return false
            end
        end
        if i <= 12
            if grid[i] = grid[i + 4]
                return false
            end
        end
    end
    return true
end

function draw()
    clear()
    write(16, 12, "Score " + score, "black", "heading")
    write(150, 14, "Best " + best, "darkgray")
    button(248, 9, 92, 28, "New game")
    box(14, 46, 328, 328, "#9A9184")
    for i from 1 to 16
        col = (i - 1) % 4
        x = 22 + col * 80
        y = 54 + (i - 1 - col) / 4 * 80
        v = grid[i]
        if v = 0
            box(x, y, 72, 72, "#B9B0A2")
        else
            box(x, y, 72, 72, colors[min(v, length(colors))])
            value = 1
            repeat v times
                value = value * 2
            end
            size = "huge"
            if value > 999
                size = "big"
            end
            ink = "white"
            if v < 3
                ink = "#5A5248"
            end
            tall = 23
            if size = "big"
                tall = 14
            end
            write(x + 36 - textwidth(value, size) / 2, y + 36 - tall, value, ink, size)
        end
    end
    if over
        panel(84, 170, 188, 64)
        write(108, 178, "No more moves", "black", "heading")
        write(112, 206, "Press N to play again.", "darkgray")
    end
end

function start()
    grid = []
    repeat 16 times
        add 0 to grid
    end
    score = 0
    over = false
    new_number()
    new_number()
    draw()
end

window("Merge", 356, 386)
saved = load(file_name)
if saved != nothing
    if number(saved) != nothing
        best = number(saved)
    end
end
start()

when click(x, y)
    if inside(x, y, 248, 9, 92, 28)
        start()
    end
end

when key(k)
    if k = "n"
        start()
    else if not over and contains(["left", "right", "up", "down"], k)
        if slide(k)
            new_number()
            if score > best
                best = score
            end
            over = stuck()
            if over
                save(file_name, text(best))
            end
            draw()
        end
    end
end
