# Calendar - click a day, type a note for it and press Enter. Notes are kept in calendar.txt.
# App: Office 1.0

use "kit.gp"

month_names = ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"]
day_names = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"]
file_name = "calendar.txt"
notes = {}
shown_year = 2026
shown_month = 1
shown_day = 1
typed = ""
status = ""
cell_w = 84
cell_h = 56
left = 10
top = 70

function leap(y)
    return (y % 4 = 0 and y % 100 != 0) or y % 400 = 0
end

function days_in(y, m)
    if m = 2 and leap(y)
        return 29
    end
    return [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m]
end

# The weekday of the first of a month: 0 is Sunday. 1 January 1601 was a Monday.
function first_weekday(y, m)
    past = y - 1601
    days = 1 + past * 365 + whole(past / 4) - whole(past / 100) + whole(past / 400)
    for i from 1 to m - 1
        days = days + days_in(y, i)
    end
    return days % 7
end

function date_name(y, m, d)
    return y + "-" + two(m) + "-" + two(d)
end

function load_notes()
    words = load(file_name)
    if words = nothing
        return
    end
    for each entry in split(words, char(10))
        if length(entry) > 11 and slice(entry, 11, 11) = " "
            notes[slice(entry, 1, 10)] = trim(slice(entry, 12))
        end
    end
end

function note_on(d)
    name = date_name(shown_year, shown_month, d)
    if has(notes, name)
        return notes[name]
    end
    return ""
end

function keep_note()
    name = date_name(shown_year, shown_month, shown_day)
    kept = {}
    for each old in notes
        if old != name
            kept[old] = notes[old]
        end
    end
    if trim(typed) != ""
        kept[name] = trim(typed)
    end
    notes = kept
    lines = []
    for each old in sort(keys(notes))
        add old + " " + notes[old] to lines
    end
    status = "Saved."
    if not save(file_name, join(lines, char(10)))
        status = "The note could not be saved."
    end
end

function draw_note()
    y = top + 6 * cell_h + 28
    box(0, y - 2, left * 2 + cell_w * 7, 62, "face")
    write(left, y, month_names[shown_month] + " " + shown_day + ": type a note and press Enter.", "darkgray")
    write(left + 420, y, status, "darkgreen")
    field(left, y + 22, cell_w * 7, 28)
    write(left + 8, y + 28, tail(typed + "_", cell_w * 7 - 16), "black")
end

function draw()
    clear()
    write(left + 2, 8, month_names[shown_month] + " " + shown_year, "logo", 2)
    button(left + 330, 10, 60, 28, "Back")
    button(left + 396, 10, 80, 28, "Today")
    button(left + 482, 10, 60, 28, "Next")
    for i from 0 to 6
        write(left + i * cell_w + 28, top - 20, day_names[i + 1], "darkgray")
    end
    field(left - 2, top - 2, cell_w * 7 + 4, cell_h * 6 + 4, "lightgray")
    first = first_weekday(shown_year, shown_month)
    last = days_in(shown_year, shown_month)
    for i from 0 to 41
        d = i - first + 1
        x = left + (i % 7) * cell_w
        y = top + whole(i / 7) * cell_h
        if d >= 1 and d <= last
            color = "white"
            if i % 7 = 0 or i % 7 = 6
                color = "#EEF1F5"
            end
            box(x, y, cell_w - 1, cell_h - 1, color)
            ink = "black"
            if d = day() and shown_month = month() and shown_year = year()
                box(x + 3, y + 3, 24, 20, "logo")
                ink = "white"
            end
            write(x + 7, y + 4, d, ink)
            words = note_on(d)
            if words != ""
                box(x + 4, y + 28, cell_w - 9, 20, "#FFF0B0")
                write(x + 7, y + 29, fit(words, cell_w - 16), "black")
            end
            if d = shown_day
                outline(x, y, cell_w - 1, cell_h - 1, "logo")
                outline(x + 1, y + 1, cell_w - 3, cell_h - 3, "logo")
            end
        end
    end
    draw_note()
end

function go(y, m, d)
    if m < 1
        m = 12
        y = y - 1
    else if m > 12
        m = 1
        y = y + 1
    end
    if y < 1601 or y > 9999
        return
    end
    shown_year = y
    shown_month = m
    shown_day = min(d, days_in(y, m))
    typed = note_on(shown_day)
    status = ""
    draw()
end

function go_days(count)
    d = shown_day + count
    if d < 1
        go(shown_year, shown_month - 1, 31)
        go(shown_year, shown_month, shown_day + d)
    else if d > days_in(shown_year, shown_month)
        go(shown_year, shown_month + 1, d - days_in(shown_year, shown_month))
    else
        go(shown_year, shown_month, d)
    end
end

window("Calendar", left * 2 + cell_w * 7, top + 6 * cell_h + 92)
load_notes()
go(year(), month(), day())

when click(x, y)
    if inside(x, y, left + 330, 10, 60, 28)
        go(shown_year, shown_month - 1, shown_day)
    else if inside(x, y, left + 396, 10, 80, 28)
        go(year(), month(), day())
    else if inside(x, y, left + 482, 10, 60, 28)
        go(shown_year, shown_month + 1, shown_day)
    else if inside(x, y, left, top, cell_w * 7, cell_h * 6)
        d = whole((y - top) / cell_h) * 7 + whole((x - left) / cell_w) - first_weekday(shown_year, shown_month) + 1
        if d >= 1 and d <= days_in(shown_year, shown_month)
            go(shown_year, shown_month, d)
        end
    end
end

when key(k)
    if k = "enter"
        keep_note()
        draw()
    else if k = "left"
        go_days(-1)
    else if k = "right"
        go_days(1)
    else if k = "up"
        go_days(-7)
    else if k = "down"
        go_days(7)
    else if k = "pageup"
        go(shown_year, shown_month - 1, shown_day)
    else if k = "pagedown"
        go(shown_year, shown_month + 1, shown_day)
    else
        typed = type_into(typed, k, 120)
        status = ""
        draw_note()
    end
end
