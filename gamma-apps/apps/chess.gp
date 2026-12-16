# Chess - play against the computer, or with a friend at the same screen.
# App: Games 1.0
# Click a piece, then click one of the marked squares.

use "kit.gp"

# The board is a list of 120 places: 8 rows of 8 squares with a border around them.
# White pieces are 1 to 6, black pieces are -1 to -6, 0 is empty and 99 is the border.
PAWN = 1
KNIGHT = 2
BISHOP = 3
ROOK = 4
QUEEN = 5
KING = 6
BORDER = 99
signs = ["♟", "♞", "♝", "♜", "♛", "♚"]
outlines = ["♙", "♘", "♗", "♖", "♕", "♔"]
letters = ["", "N", "B", "R", "Q", "K"]
prices = [100, 320, 330, 500, 900, 0]

knight_steps = [-21, -19, -12, -8, 8, 12, 19, 21]
straight = [-10, -1, 1, 10]
diagonal = [-11, -9, 9, 11]
all_ways = [-10, -1, 1, 10, -11, -9, 9, 11]

board = []
squares = []
worth = []
turn = 1
passing = 0
rights = []
kings = []
balance = 0
quiet = 0

played = []
notes = []
seen = []
legal = []
chosen = 0
promoting = 0
result = ""
thinking = false
flipped = false
friend = false
level = 2
levels = ["Easy", "Normal", "Hard"]
limits = [300, 3000, 10000]
deadline = 0
late = false
best_move = 0

cell = 48
left = 26
top = 10
side_x = 428

function row_of(s)
    return whole((s - 22) / 10)
end

function col_of(s)
    return (s - 22) % 10
end

# How good each piece is on each square. Pieces like the middle, pawns like to walk,
# and the king likes to stay at home while the queens are there.
function place_bonus(kind, row, col)
    middle = 7 - abs(2 * row - 7) / 2 - abs(2 * col - 7) / 2
    if kind = PAWN
        bonus = (6 - row) * 4 + middle * 3
        if row = 6 and (col = 3 or col = 4)
            bonus = bonus - 24
        end
        return bonus
    else if kind = KNIGHT
        return middle * 9 - 30
    else if kind = BISHOP
        return middle * 5 - 12
    else if kind = ROOK
        if row = 1
            return 20
        end
        return middle
    else if kind = QUEEN
        return middle * 2
    end
    if row = 7 and (col = 6 or col = 2)
        return 35
    end
    return (row - 7) * 8 - middle * 4
end

function make_worth()
    worth = []
    for piece from -6 to 6
        values = []
        for s from 1 to 120
            add 0 to values
        end
        if piece != 0
            kind = abs(piece)
            for each s in squares
                row = row_of(s)
                if piece < 0
                    row = 7 - row
                end
                amount = prices[kind] + place_bonus(kind, row, col_of(s))
                if piece < 0
                    amount = -amount
                end
                values[s] = amount
            end
        end
        add values to worth
    end
end

# True if a piece of this side could capture on the square s.
function attacked(s, by)
    back = s + 10 * by
    if board[back - 1] = by or board[back + 1] = by
        return true
    end
    piece = KNIGHT * by
    for each d in knight_steps
        if board[s + d] = piece
            return true
        end
    end
    their_queen = QUEEN * by
    their_king = KING * by
    piece = ROOK * by
    for each d in straight
        t = s + d
        if board[t] = their_king
            return true
        end
        while board[t] = 0
            t = t + d
        end
        if board[t] = piece or board[t] = their_queen
            return true
        end
    end
    piece = BISHOP * by
    for each d in diagonal
        t = s + d
        if board[t] = their_king
            return true
        end
        while board[t] = 0
            t = t + d
        end
        if board[t] = piece or board[t] = their_queen
            return true
        end
    end
    return false
end

# A move is one number: where to + 1000 * where from + 1000000 * the new piece of a pawn.
# The digits above that say how promising it is, so sort() puts the best captures last.
function pawn_move(list, s, t, gain)
    if t < 30 or t > 90
        add (20 + gain) * 10000000 + QUEEN * 1000000 + s * 1000 + t to list
        add KNIGHT * 1000000 + s * 1000 + t to list
        add ROOK * 1000000 + s * 1000 + t to list
        add BISHOP * 1000000 + s * 1000 + t to list
    else
        add gain * 10000000 + s * 1000 + t to list
    end
end

function moves_of(side, captures_only)
    list = []
    for each s in squares
        kind = board[s] * side
        if kind > 0 and kind < 7
            if kind = PAWN
                ahead = -10 * side
                t = s + ahead
                if board[t] = 0 and (not captures_only or t < 30 or t > 90)
                    pawn_move(list, s, t, 0)
                    if board[s - 2 * ahead] = BORDER and board[t + ahead] = 0 and not captures_only
                        add s * 1000 + t + ahead to list
                    end
                end
                for d from -1 to 1 step 2
                    t = s + ahead + d
                    other = board[t] * side
                    if (other < 0 and other > -7) or t = passing
                        pawn_move(list, s, t, abs(other) * 10 + 9)
                    end
                end
            else if kind = KNIGHT or kind = KING
                steps = knight_steps
                if kind = KING
                    steps = all_ways
                end
                for each d in steps
                    other = board[s + d] * side
                    if other = 0
                        if not captures_only
                            add s * 1000 + s + d to list
                        end
                    else if other < 0 and other > -7
                        add (10 - kind - other * 10) * 10000000 + s * 1000 + s + d to list
                    end
                end
                if kind = KING and not captures_only
                    castling(list, s, side)
                end
            else
                steps = all_ways
                if kind = BISHOP
                    steps = diagonal
                else if kind = ROOK
                    steps = straight
                end
                for each d in steps
                    t = s + d
                    while board[t] = 0
                        if not captures_only
                            add s * 1000 + t to list
                        end
                        t = t + d
                    end
                    other = board[t] * side
                    if other < 0 and other > -7
                        add (10 - kind - other * 10) * 10000000 + s * 1000 + t to list
                    end
                end
            end
        end
    end
    return sort(list)
end

function castling(list, s, side)
    first = 1
    if side < 0
        first = 3
    end
    short = rights[first] and board[s + 1] = 0 and board[s + 2] = 0
    long = rights[first + 1] and board[s - 1] = 0 and board[s - 2] = 0 and board[s - 3] = 0
    if (short or long) and not attacked(s, -side)
        if short and not attacked(s + 1, -side)
            add s * 1000 + s + 2 to list
        end
        if long and not attacked(s - 1, -side)
            add s * 1000 + s - 2 to list
        end
    end
end

function put(s, piece)
    balance = balance - worth[board[s] + 7][s] + worth[piece + 7][s]
    board[s] = piece
end

# Plays a move and gives back what is needed to undo it.
function make(m)
    goal = m % 1000
    m = (m - goal) / 1000
    origin = m % 1000
    new_kind = (m - origin) / 1000 % 10
    piece = board[origin]
    before = [origin, goal, piece, board[goal], passing, rights, kings, balance, quiet]
    quiet = quiet + 1
    if board[goal] != 0
        quiet = 0
    end
    put(goal, piece)
    put(origin, 0)
    if abs(piece) = PAWN
        quiet = 0
        if goal = passing
            put(goal + 10 * piece, 0)
        end
        passing = 0
        if abs(goal - origin) = 20
            passing = (goal + origin) / 2
        end
        if new_kind > 0
            put(goal, new_kind * piece)
        end
    else
        passing = 0
        if abs(piece) = KING
            kings = copy(kings)
            if piece > 0
                kings[1] = goal
            else
                kings[2] = goal
            end
            if goal - origin = 2
                put(origin + 1, board[origin + 3])
                put(origin + 3, 0)
            else if origin - goal = 2
                put(origin - 1, board[origin - 4])
                put(origin - 4, 0)
            end
        end
    end
    if contains(rights, true)
        touched(origin)
        touched(goal)
    end
    turn = -turn
    return before
end

function touched(s)
    if s = 96 or s = 99 or s = 92 or s = 26 or s = 29 or s = 22
        rights = copy(rights)
        if s = 96 or s = 99
            rights[1] = false
        end
        if s = 96 or s = 92
            rights[2] = false
        end
        if s = 26 or s = 29
            rights[3] = false
        end
        if s = 26 or s = 22
            rights[4] = false
        end
    end
end

function unmake(before)
    turn = -turn
    origin = before[1]
    goal = before[2]
    piece = before[3]
    board[origin] = piece
    board[goal] = before[4]
    passing = before[5]
    rights = before[6]
    kings = before[7]
    balance = before[8]
    quiet = before[9]
    if abs(piece) = PAWN and goal = passing
        board[goal + 10 * piece] = -piece
    else if abs(piece) = KING and goal - origin = 2
        board[origin + 3] = board[origin + 1]
        board[origin + 1] = 0
    else if abs(piece) = KING and origin - goal = 2
        board[origin - 4] = board[origin - 1]
        board[origin - 1] = 0
    end
end

function king_square(side)
    if side > 0
        return kings[1]
    end
    return kings[2]
end

function in_check()
    return attacked(king_square(turn), -turn)
end

# The moves that do not leave the own king in check.
function legal_moves()
    good = []
    for each m in moves_of(turn, false)
        before = make(m)
        if not attacked(king_square(-turn), turn)
            add m to good
        end
        unmake(before)
    end
    return good
end

# Looks ahead and gives back how good the position is for the side to move.
function search(depth, low, high, ply)
    if time() > deadline
        late = true
        return 0
    end
    resting = depth <= 0
    if resting
        score = balance * turn
        if score >= high or depth < -5
            return score
        end
        low = max(low, score)
    end
    list = moves_of(turn, resting)
    found = resting
    for i from length(list) to 1 step -1
        before = make(list[i])
        if attacked(king_square(-turn), turn)
            unmake(before)
        else
            found = true
            score = -search(depth - 1, -high, -low, ply + 1)
            unmake(before)
            if late
                return 0
            end
            if score > low
                low = score
                if low >= high
                    return low
                end
            end
        end
    end
    if not found
        if in_check()
            return ply - 30000
        end
        return 0
    end
    return low
end

function think()
    thinking = true
    draw()
    wait(30)
    deadline = time() + limits[level]
    late = false
    order = reverse(legal)
    answer = order[1]
    deepest = 8
    if level = 1
        deepest = 1
    end
    for depth from 1 to deepest
        best = -40000
        pick = order[1]
        for each m in order
            before = make(m)
            extra = 0
            if length(played) < 12
                extra = random(0, 12)
            end
            score = extra - search(depth - 1, -40000, extra - best, 1)
            if count_seen() > 0
                score = 0
            end
            unmake(before)
            if late
                stop
            end
            if score > best
                best = score
                pick = m
            end
        end
        if late
            stop
        end
        answer = pick
        remove find(order, pick) from order
        insert(order, 1, pick)
        if best > 29000 or best < -29000 or length(order) = 1
            stop
        end
    end
    thinking = false
    play(answer)
end

function position()
    return join(board, ",") + turn + join(rights, "") + passing
end

function count_seen()
    now = position()
    n = 0
    for each old in seen
        if old = now
            n = n + 1
        end
    end
    return n
end

function square_name(s)
    return char(97 + col_of(s)) + (8 - row_of(s))
end

function move_name(m, before)
    kind = abs(before[3])
    origin = before[1]
    goal = before[2]
    if kind = KING and goal - origin = 2
        return "O-O"
    else if kind = KING and origin - goal = 2
        return "O-O-O"
    end
    between = "-"
    if before[4] != 0 or (kind = PAWN and goal = before[5])
        between = "x"
    end
    name = letters[kind] + square_name(origin) + between + square_name(goal)
    new_kind = whole(m / 1000000) % 10
    if new_kind > 0
        name = name + "=" + letters[new_kind]
    end
    return name
end

# Nobody can win with only a king and one knight or bishop.
function too_few_pieces()
    small = 0
    for each s in squares
        kind = abs(board[s])
        if kind = PAWN or kind = ROOK or kind = QUEEN
            return false
        else if kind = KNIGHT or kind = BISHOP
            small = small + 1
        end
    end
    return small < 2
end

function play(m)
    before = make(m)
    add before to played
    name = move_name(m, before)
    legal = legal_moves()
    chosen = 0
    if length(legal) = 0
        if in_check()
            name = name + "#"
            result = "Checkmate. White wins!"
            if turn > 0
                result = "Checkmate. Black wins!"
            end
        else
            result = "Stalemate. It is a draw."
        end
    else if in_check()
        name = name + "+"
    end
    add name to notes
    add position() to seen
    if result = ""
        if too_few_pieces()
            result = "A draw: too few pieces."
        else if quiet >= 100
            result = "A draw: 50 quiet moves."
        else if count_seen() >= 3
            result = "A draw by repetition."
        end
    end
    draw()
end

function computer_turn()
    if friend or result != ""
        return false
    end
    if flipped
        return turn > 0
    end
    return turn < 0
end

function take_back()
    count = 1
    if not friend and not computer_turn()
        count = 2
    end
    if length(played) < count
        return
    end
    repeat count times
        unmake(played[length(played)])
        remove length(played) from played
        remove length(notes) from notes
        remove length(seen) from seen
    end
    result = ""
    chosen = 0
    promoting = 0
    legal = legal_moves()
end

function start()
    board = []
    squares = []
    for s from 1 to 120
        add BORDER to board
    end
    back_row = [ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK]
    for row from 0 to 7
        for col from 0 to 7
            s = 22 + row * 10 + col
            add s to squares
            board[s] = 0
            if row = 0
                board[s] = -back_row[col + 1]
            else if row = 1
                board[s] = -PAWN
            else if row = 6
                board[s] = PAWN
            else if row = 7
                board[s] = back_row[col + 1]
            end
        end
    end
    if length(worth) = 0
        make_worth()
    end
    turn = 1
    passing = 0
    rights = [true, true, true, true]
    kings = [96, 26]
    balance = 0
    quiet = 0
    played = []
    notes = []
    chosen = 0
    promoting = 0
    result = ""
    seen = [position()]
    legal = legal_moves()
end

function square_x(s)
    col = col_of(s)
    if flipped
        col = 7 - col
    end
    return left + col * cell
end

function square_y(s)
    row = row_of(s)
    if flipped
        row = 7 - row
    end
    return top + row * cell
end

function draw_piece(piece, x, y)
    kind = abs(piece)
    x = x + (cell - textwidth(signs[kind], 3)) / 2
    if piece > 0
        write(x, y, signs[kind], "white", 3)
        write(x, y, outlines[kind], "black", 3)
    else
        write(x, y, signs[kind], rgb(28, 28, 34), 3)
    end
end

function message()
    if result != ""
        return result
    else if thinking
        return "Thinking..."
    else if promoting != 0
        return "Choose the new piece."
    end
    who = "White to move."
    if turn < 0
        who = "Black to move."
    end
    if in_check()
        who = "Check! " + who
    end
    return who
end

function draw_board()
    field(left - 2, top - 2, cell * 8 + 4, cell * 8 + 4)
    last = []
    if length(played) > 0
        last = slice(played[length(played)], 1, 2)
    end
    targets = []
    if chosen != 0
        for each m in legal
            if whole(m / 1000) % 1000 = chosen
                add m % 1000 to targets
            end
        end
    end
    for each s in squares
        x = square_x(s)
        y = square_y(s)
        dark = (row_of(s) + col_of(s)) % 2 = 1
        color = "#E4DCC8"
        if s = chosen
            color = "#7FB069"
        else if contains(last, s)
            color = "#D8C56A"
            if dark
                color = "#BCA54A"
            end
        else if dark
            color = "#7B8FA8"
        end
        box(x, y, cell, cell, color)
        if contains(targets, s)
            circle(x + cell / 2, y + cell / 2, 7, "#4E8A3A")
            outline(x + 1, y + 1, cell - 2, cell - 2, "#4E8A3A")
        end
        if board[s] != 0
            draw_piece(board[s], x, y)
        end
    end
    for i from 0 to 7
        number_at = 8 - i
        letter_at = char(97 + i)
        if flipped
            number_at = i + 1
            letter_at = char(104 - i)
        end
        write(10, top + i * cell + 16, number_at, "darkgray")
        write(left + i * cell + 20, top + 8 * cell + 4, letter_at, "darkgray")
    end
    if promoting != 0
        panel(left + 86, top + 150, 212, 70)
        for i from 1 to 4
            draw_piece([QUEEN, ROOK, BISHOP, KNIGHT][i] * turn, left + 96 + (i - 1) * 48, top + 160)
        end
    end
end

function draw()
    clear()
    draw_board()
    field(side_x, 8, 200, 28, "face")
    write(side_x + 8, 14, message(), "black")
    field(side_x, 44, 200, 214)
    first = max(0, whole((length(notes) + 1) / 2) - 11)
    for i from 0 to 10
        at = (first + i) * 2 + 1
        if at <= length(notes)
            write(side_x + 8, 49 + i * 19, (first + i + 1) + ".", "gray")
            write(side_x + 36, 49 + i * 19, notes[at], "black")
            if at < length(notes)
                write(side_x + 116, 49 + i * 19, notes[at + 1], "black")
            end
        end
    end
    button(side_x, 268, 96, 28, "New game")
    button(side_x + 104, 268, 96, 28, "Take back")
    button(side_x, 304, 200, 28, "Turn the board")
    if friend
        button(side_x, 340, 200, 28, "Two players")
    else
        button(side_x, 340, 200, 28, "Against the computer")
        button(side_x, 376, 200, 28, "Level: " + levels[level])
    end
end

function choose(s)
    if chosen != 0
        for each m in legal
            if m % 1000 = s and whole(m / 1000) % 1000 = chosen
                if whole(m / 1000000) % 10 > 0
                    promoting = s
                    draw()
                else
                    play(m)
                end
                return
            end
        end
    end
    chosen = 0
    if board[s] * turn > 0
        chosen = s
    end
    draw()
end

function promote(i)
    kind = [QUEEN, ROOK, BISHOP, KNIGHT][i]
    for each m in legal
        if m % 1000 = promoting and whole(m / 1000) % 10000 = chosen + kind * 1000
            promoting = 0
            play(m)
            return
        end
    end
end

window("Chess", side_x + 212, top + cell * 8 + 24)
start()
draw()
timer(200)

when click(x, y)
    if inside(x, y, side_x, 268, 96, 28)
        start()
    else if inside(x, y, side_x + 104, 268, 96, 28)
        take_back()
    else if inside(x, y, side_x, 304, 200, 28)
        flipped = not flipped
    else if inside(x, y, side_x, 340, 200, 28)
        friend = not friend
    else if inside(x, y, side_x, 376, 200, 28) and not friend
        level = level % 3 + 1
    else if promoting != 0
        if inside(x, y, left + 96, top + 150, 192, 70)
            promote(whole((x - left - 96) / 48) + 1)
            return
        end
        promoting = 0
        chosen = 0
    else if inside(x, y, left, top, cell * 8, cell * 8) and result = "" and not computer_turn()
        col = whole((x - left) / cell)
        row = whole((y - top) / cell)
        if flipped
            col = 7 - col
            row = 7 - row
        end
        choose(22 + row * 10 + col)
        return
    end
    draw()
end

when tick()
    if computer_turn()
        think()
    end
end
