# Noughts and Crosses - a G+ app for two players. X goes first.
# App: Games 1.0

board = ["", "", "", "", "", "", "", "", ""]
turn = "X"
winner = ""
lines = [[1, 2, 3], [4, 5, 6], [7, 8, 9], [1, 4, 7], [2, 5, 8], [3, 6, 9], [1, 5, 9], [3, 5, 7]]

function whole(n)
    return n - n % 1
end

function draw()
    clear()
    field(14, 14, 304, 304)
    for i from 1 to 2
        box(16 + i * 100 - 1, 20, 2, 292, "shadow")
        box(20, 16 + i * 100 - 1, 292, 2, "shadow")
    end
    for cell from 1 to 9
        cx = 66 + ((cell - 1) % 3) * 100
        cy = 66 + whole((cell - 1) / 3) * 100
        if board[cell] = "X"
            for d from -2 to 2
                line(cx - 28 + d, cy - 28, cx + 28 + d, cy + 28, "logo")
                line(cx + 28 + d, cy - 28, cx - 28 + d, cy + 28, "logo")
            end
        else if board[cell] = "O"
            circle(cx, cy, 31, "darkred")
            circle(cx, cy, 26, "white")
        end
    end
    if winner = ""
        message = "Player " + turn + ", it is your turn."
    else if winner = "draw"
        message = "It is a draw. Click New game."
    else
        message = winner + " wins! Click New game."
    end
    field(14, 330, 210, 26, "face")
    write(22, 335, message, "black")
    button(232, 330, 86, 26, "New game")
end

function check()
    for each l in lines
        a = board[l[1]]
        if a != "" and a = board[l[2]] and a = board[l[3]]
            return a
        end
    end
    if not contains(board, "")
        return "draw"
    end
    return ""
end

window("Noughts and Crosses", 332, 368)
draw()

when click(x, y)
    if inside(x, y, 232, 330, 86, 26)
        board = ["", "", "", "", "", "", "", "", ""]
        winner = ""
        turn = "X"
    else if winner = "" and inside(x, y, 16, 16, 300, 300)
        cell = whole((x - 16) / 100) + 3 * whole((y - 16) / 100) + 1
        if board[cell] = ""
            board[cell] = turn
            winner = check()
            if turn = "X"
                turn = "O"
            else
                turn = "X"
            end
        end
    end
    draw()
end
