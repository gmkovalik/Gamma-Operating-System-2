# Budget - write down what comes in and what goes out, and see where the money went.
# App: Tools 1.0
# Type an amount and some words, like: 12.50 lunch. A plus sign means money coming in: +900 pay.

use "kit.gp"

file_name = "budget.txt"
groups = ["Home", "Food", "Travel", "Fun", "Health", "Other"]
colors = ["#4A6FB5", "#5E9E4A", "#D07F35", "#8A5CA8", "#C04A4A", "#6B7480"]
entries = []
typed = ""
group = 2
shown_year = 2026
shown_month = 1
note = "Type like: 12.50 lunch, or +900 pay"
ROOM = 13
first_shown = 1

# Every entry is [year-month-day, amount, group, words].
function load_entries()
    data = load(file_name)
    if data = nothing
        return
    end
    for each row in split(data, char(10))
        parts = split(row, char(9))
        if length(parts) = 4
            amount = number(parts[2])
            kind = number(parts[3])
            if amount != nothing and kind != nothing
                add [parts[1], amount, min(max(kind, 1), length(groups)), parts[4]] to entries
            end
        end
    end
end

function save_entries()
    lines = []
    for each e in entries
        add join(e, char(9)) to lines
    end
    if not save(file_name, join(lines, char(10)))
        note = "It could not be saved."
    end
end

function month_name()
    return shown_year + "-" + two(shown_month)
end

function money(amount)
    sign = ""
    if amount < 0
        sign = "-"
        amount = -amount
    end
    cents = round(amount * 100)
    return sign + whole(cents / 100) + "." + two(cents % 100)
end

function of_month()
    found = []
    for i from length(entries) to 1 step -1
        if slice(entries[i][1], 1, 7) = month_name()
            add i to found
        end
    end
    return found
end

function draw()
    clear()
    field(10, 10, 330, 28)
    words = typed + "_"
    if typed = ""
        words = note
    end
    write(18, 16, tail(words, 312), "black")
    button(348, 10, 92, 28, groups[group])
    found = of_month()
    button(454, 10, 34, 28, "<")
    write(502, 16, month_name(), "black")
    button(566, 10, 34, 28, ">")
    field(10, 48, 430, ROOM * 24 + 6)
    first_shown = min(max(first_shown, 1), max(length(found) - ROOM + 1, 1))
    for i from first_shown to min(length(found), first_shown + ROOM - 1)
        e = entries[found[i]]
        y = 51 + (i - first_shown) * 24
        box(16, y + 6, 10, 10, colors[e[3]])
        write(34, y + 3, slice(e[1], 9, 10), "gray")
        write(60, y + 3, fit(e[4], 220), "black")
        ink = "black"
        if e[2] > 0
            ink = "darkgreen"
        end
        write(380 - textwidth(money(e[2])), y + 3, money(e[2]), ink)
        button(396, y + 1, 36, 21, "X")
    end
    came = 0
    went = 0
    sums = [0, 0, 0, 0, 0, 0]
    for each i in found
        e = entries[i]
        if e[2] > 0
            came = came + e[2]
        else
            went = went - e[2]
            sums[e[3]] = sums[e[3]] - e[2]
        end
    end
    panel(454, 48, 196, ROOM * 24 + 6)
    write(464, 58, "Came in", "darkgray")
    write(640 - textwidth(money(came)), 58, money(came), "darkgreen")
    write(464, 78, "Went out", "darkgray")
    write(640 - textwidth(money(went)), 78, money(went), "black")
    write(464, 98, "Left", "darkgray")
    write(640 - textwidth(money(came - went), "bold"), 98, money(came - went), "black", "bold")
    biggest = 1
    for each s in sums
        biggest = max(biggest, s)
    end
    for i from 1 to length(groups)
        y = 132 + (i - 1) * 36
        write(464, y, groups[i], "darkgray")
        write(640 - textwidth(money(sums[i])), y, money(sums[i]), "black")
        box(464, y + 18, 176, 8, "lightgray")
        box(464, y + 18, sums[i] / biggest * 176, 8, colors[i])
    end
    button(10, 62 + ROOM * 24, 50, 28, "Up")
    button(66, 62 + ROOM * 24, 56, 28, "Down")
    write(136, 68 + ROOM * 24, length(found) + " entries in this month", "darkgray")
end

function add_entry()
    words = trim(typed)
    gap = find(words + " ", " ")
    amount = number(replace(replace(slice(words, 1, gap - 1), "+", ""), ",", "."))
    if amount = nothing or words = ""
        typed = ""
        note = "Start with the amount, like: 12.50 lunch"
        return
    end
    if slice(words, 1, 1) != "+"
        amount = -abs(amount)
    end
    what = trim(slice(words, gap + 1))
    if what = ""
        what = groups[group]
    end
    d = 1
    if shown_year = year() and shown_month = month()
        d = day()
    end
    add [month_name() + "-" + two(d), amount, group, what] to entries
    typed = ""
    first_shown = 1
    save_entries()
end

function turn_month(way)
    shown_month = shown_month + way
    if shown_month < 1
        shown_month = 12
        shown_year = shown_year - 1
    else if shown_month > 12
        shown_month = 1
        shown_year = shown_year + 1
    end
    first_shown = 1
end

window("Budget", 660, 62 + ROOM * 24 + 38)
shown_year = year()
shown_month = month()
load_entries()
draw()

when click(x, y)
    if inside(x, y, 348, 10, 92, 28)
        group = group % length(groups) + 1
    else if inside(x, y, 454, 10, 34, 28)
        turn_month(-1)
    else if inside(x, y, 566, 10, 34, 28)
        turn_month(1)
    else if inside(x, y, 396, 51, 36, ROOM * 24)
        found = of_month()
        i = first_shown + whole((y - 51) / 24)
        if i <= length(found)
            remove found[i] from entries
            save_entries()
        end
    else if inside(x, y, 10, 62 + ROOM * 24, 50, 28)
        first_shown = first_shown - ROOM
    else if inside(x, y, 66, 62 + ROOM * 24, 56, 28)
        first_shown = first_shown + ROOM
    end
    draw()
end

when key(k)
    if k = "enter"
        add_entry()
    else if k = "tab"
        group = group % length(groups) + 1
    else
        typed = type_into(typed, k, 80)
    end
    draw()
end
