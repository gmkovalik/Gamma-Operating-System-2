# Blocks - fill whole rows with the falling pieces to make the rows go away.
# App: Games 1.0
# Left and right move, up turns, down hurries, space drops, P pauses.

COLS = 10
ROWS = 20
cell = 22
left = 12
top = 12
side_x = 252

# Every piece is four squares [column, row], a turning box size and a color.
shapes = [[[0, 1], [1, 1], [2, 1], [3, 1]], [[0, 0], [1, 0], [0, 1], [1, 1]], [[1, 0], [0, 1], [1, 1], [2, 1]], [[1, 0], [2, 0], [0, 1], [1, 1]], [[0, 0], [1, 0], [1, 1], [2, 1]], [[0, 0], [0, 1], [1, 1], [2, 1]], [[2, 0], [0, 1], [1, 1], [2, 1]]]
boxes = [4, 2, 3, 3, 3, 3, 3]
colors = ["#3FA7B5", "#D9B23A", "#8A5CA8", "#5E9E4A", "#C04A4A", "#4A6FB5", "#D07F35"]

board = []
piece = []
kind = 1
piece_x = 4
piece_y = 1
next_kind = 1
score = 0
gone = 0
best = 0
over = false
paused = false
file_name = "blocks.txt"

function level()
    return min((gone - gone % 10) / 10 + 1, 12)
end

function fits(squares, x, y)
    for each s in squares
        col = x + s[1]
        row = y + s[2]
        if col < 1 or col > COLS or row > ROWS
            return false
        else if row >= 1
            if board[row][col] != 0
                return false
            end
        end
    end
    return true
end

function draw_cell(x, y, color)
    box(x, y, cell - 1, cell - 1, color)
    box(x, y, cell - 1, 2, "#E8ECF0")
    box(x, y, 2, cell - 1, "#E8ECF0")
end

function draw_piece(squares, x, y, color, ghost)
    for each s in squares
        row = y + s[2]
        if row >= 1
            px = left + (x + s[1] - 1) * cell
            py = top + (row - 1) * cell
            if ghost
                outline(px, py, cell - 1, cell - 1, color)
            else
                draw_cell(px, py, color)
            end
        end
    end
end

function draw_board()
    box(left, top, COLS * cell, ROWS * cell, "#1B2028")
    for row from 1 to ROWS
        cells = board[row]
        for col from 1 to COLS
            if cells[col] != 0
                draw_cell(left + (col - 1) * cell, top + (row - 1) * cell, colors[cells[col]])
            end
        end
    end
    if not over
        low = piece_y
        while fits(piece, piece_x, low + 1)
            low = low + 1
        end
        draw_piece(piece, piece_x, low, "#5A6472", true)
        draw_piece(piece, piece_x, piece_y, colors[kind], false)
    end
    if over or paused
        panel(left + 24, top + 180, 172, 62)
        if over
            write(left + 46, top + 186, "Game over", "black", 2)
            write(left + 40, top + 216, "Press Enter to play.", "darkgray")
        else
            write(left + 68, top + 186, "Paused", "black", 2)
            write(left + 42, top + 216, "Press P to go on.", "darkgray")
        end
    end
end

function draw_side()
    box(side_x, 10, 140, 250, "face")
    write(side_x, 10, "Next", "darkgray")
    field(side_x, 30, 130, 76, "#1B2028")
    for each s in shapes[next_kind]
        draw_cell(side_x + 22 + s[1] * cell, 46 + s[2] * cell, colors[next_kind])
    end
    write(side_x, 122, "Score", "darkgray")
    write(side_x, 138, score, "black", 2)
    write(side_x, 174, "Rows: " + gone, "black")
    write(side_x, 194, "Level: " + level(), "black")
    write(side_x, 214, "Best: " + best, "black")
end

function speed()
    timer(max(700 - level() * 55, 60))
end

function new_piece()
    kind = next_kind
    next_kind = random(1, 7)
    piece = shapes[kind]
    piece_x = 4
    if kind = 2
        piece_x = 5
    end
    piece_y = 1
    if not fits(piece, piece_x, piece_y)
        over = true
        timer(0)
        if score > best
            best = score
            save(file_name, text(best))
        end
    end
end

function start()
    board = []
    repeat ROWS times
        add empty_row() to board
    end
    score = 0
    gone = 0
    over = false
    paused = false
    next_kind = random(1, 7)
    new_piece()
    speed()
    draw_side()
    draw_board()
end

function empty_row()
    row = []
    repeat COLS times
        add 0 to row
    end
    return row
end

function land()
    for each s in piece
        if piece_y + s[2] >= 1
            board[piece_y + s[2]][piece_x + s[1]] = kind
        end
    end
    cleared = 0
    for row from 1 to ROWS
        if not contains(board[row], 0)
            remove row from board
            insert(board, 1, empty_row())
            cleared = cleared + 1
        end
    end
    if cleared > 0
        score = score + [100, 300, 500, 800][cleared] * level()
        gone = gone + cleared
    end
    new_piece()
    if not over
        speed()
    end
    draw_side()
end

function try_move(squares, x, y)
    if fits(squares, x, y)
        piece = squares
        piece_x = x
        piece_y = y
        draw_board()
        return true
    end
    return false
end

# Turns the piece, and moves it aside when a wall is in the way.
function turn_piece()
    turned = []
    for each s in piece
        add [boxes[kind] - 1 - s[2], s[1]] to turned
    end
    for each aside in [0, -1, 1, -2, 2]
        if try_move(turned, piece_x + aside, piece_y)
            return
        end
    end
end

function step_down()
    if not try_move(piece, piece_x, piece_y + 1)
        land()
        draw_board()
        return false
    end
    return true
end

window("Blocks", side_x + 142, top * 2 + ROWS * cell)
clear()
field(left - 2, top - 2, COLS * cell + 4, ROWS * cell + 4)
saved = load(file_name)
if saved != nothing
    if number(saved) != nothing
        best = number(saved)
    end
end
button(side_x, 280, 130, 28, "New game")
button(side_x, 314, 130, 28, "Pause")
write(side_x, 356, "Arrows move and turn", "darkgray")
write(side_x, 376, "Space drops", "darkgray")
start()

function pause()
    if over
        return
    end
    paused = not paused
    if paused
        timer(0)
    else
        speed()
    end
    draw_board()
end

when click(x, y)
    if inside(x, y, side_x, 280, 130, 28)
        start()
    else if inside(x, y, side_x, 314, 130, 28)
        pause()
    end
end

when key(k)
    if k = "enter" and over
        start()
    else if k = "p"
        pause()
    else if over or paused
        return
    else if k = "left"
        try_move(piece, piece_x - 1, piece_y)
    else if k = "right"
        try_move(piece, piece_x + 1, piece_y)
    else if k = "up"
        turn_piece()
    else if k = "down"
        step_down()
    else if k = "space"
        while fits(piece, piece_x, piece_y + 1)
            piece_y = piece_y + 1
            score = score + 1
        end
        step_down()
    end
end

when tick()
    if not over and not paused
        step_down()
    end
end
