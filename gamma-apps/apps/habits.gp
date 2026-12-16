# Habits - tick off the things you want to do every day, and see how long you keep it up.
# App: Tools 1.0

use "kit.gp"

file_name = "habits.txt"
habits = []
typed = ""
days = []
ROOM = 10

# The last seven days as texts like 2026-12-15, today last.
function find_days()
    lengths = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
    y = year()
    m = month()
    d = day()
    days = []
    repeat 7 times
        insert(days, 1, y + "-" + two(m) + "-" + two(d))
        d = d - 1
        if d = 0
            m = m - 1
            if m = 0
                m = 12
                y = y - 1
            end
            d = lengths[m]
            if m = 2 and ((y % 4 = 0 and y % 100 != 0) or y % 400 = 0)
                d = 29
            end
        end
    end
end

# Every habit is [name, list of days] and one line of the file: the name, a tab, then the days.
function load_habits()
    data = load(file_name)
    if data = nothing
        return
    end
    for each entry in split(data, char(10))
        parts = split(entry, char(9))
        if length(parts) = 2
            done = []
            if parts[2] != ""
                done = split(parts[2], ",")
            end
            add [parts[1], done] to habits
        end
    end
end

function save_habits()
    lines = []
    for each h in habits
        add h[1] + char(9) + join(h[2], ",") to lines
    end
    save(file_name, join(lines, char(10)))
end

function draw()
    clear()
    field(10, 10, 440, 28)
    words = typed + "_"
    if typed = ""
        words = "Type a new habit and press Enter"
    end
    write(18, 16, tail(words, 420), "black")
    field(10, 48, 440, ROOM * 30 + 26)
    for i from 1 to 7
        write(194 + i * 28, 53, slice(days[i], 9, 10), "gray")
    end
    for i from 1 to length(habits)
        y = 74 + (i - 1) * 30
        write(20, y + 6, fit(habits[i][1], 188), "black")
        for j from 1 to 7
            color = "lightgray"
            if contains(habits[i][2], days[j])
                color = "#5E9E4A"
            end
            box(191 + j * 28, y + 3, 24, 24, color)
        end
        button(419, y + 3, 26, 24, "X")
    end
    write(12, 84 + ROOM * 30, "Click the squares. The one on the right is today.", "darkgray")
end

window("Habits", 460, 108 + ROOM * 30)
find_days()
load_habits()
draw()

when click(x, y)
    i = whole((y - 74) / 30) + 1
    if i < 1 or i > length(habits)
        return
    end
    if x >= 419
        if lower(trim(ask "Remove " + habits[i][1] + "? Type yes.")) = "yes"
            remove i from habits
        end
    else if x >= 219 and x < 415
        d = days[whole((x - 219) / 28) + 1]
        at = find(habits[i][2], d)
        if at > 0
            remove at from habits[i][2]
        else
            add d to habits[i][2]
        end
    end
    save_habits()
    draw()
end

when key(k)
    if k = "enter"
        if trim(typed) != "" and length(habits) < ROOM
            add [trim(typed), []] to habits
            typed = ""
            save_habits()
        end
    else
        typed = type_into(typed, k, 40)
    end
    draw()
end
