# Sheets - a small spreadsheet. Click a cell, type a number, a word or a formula, press Enter.
# App: Office 1.0
# Formulas start with = like =A1*2, =(B2+B3)/2, =sum(A1:A9), =avg(B1:B5), =max(C1:C4).

use "kit.gp"
use "formulas.gp"

COLS = 8
ROWS = 18
WIDTH = 78
HEIGHT = 22
grid_left = 36
grid_top = 66
file_name = ""
charting = false

cells = {}
answers = {}
typed = ""
typing = false
here_col = 1
here_row = 1
note = "Type in a cell. Formulas start with = like =sum(A1:A9)."

function cell_name(col, row)
    return char(64 + col) + row
end

# Gives back [column, row], or nothing when the name is not a cell.
function place_of(name)
    if length(name) < 2
        return nothing
    end
    col = code(slice(name, 1, 1)) - 64
    row = number(slice(name, 2))
    if row = nothing
        return nothing
    else if col < 1 or col > COLS or row < 1 or row > ROWS or row % 1 != 0
        return nothing
    end
    return [col, row]
end

function known_answer(name)
    if not has(cells, name)
        return 0
    else if not has(answers, name)
        error("wait")
    end
    value = answers[name]
    if type(value) = "record"
        error("uses " + name)
    end
    return value
end

function named_value(name)
    if place_of(upper(name)) = nothing
        error("uses " + name + ", which is not a cell")
    end
    return known_answer(upper(name))
end

function named_range(first, last)
    a = place_of(first)
    b = place_of(last)
    if a = nothing or b = nothing
        error("has a bad range")
    end
    values = []
    for row from min(a[2], b[2]) to max(a[2], b[2])
        for col from min(a[1], b[1]) to max(a[1], b[1])
            name = cell_name(col, row)
            if has(cells, name)
                value = known_answer(name)
                if type(value) = "number"
                    add value to values
                end
            end
        end
    end
    return values
end

# Formulas can need each other, so this goes round until nothing new can be worked out.
function recalculate()
    answers = {}
    waiting = []
    for each name in cells
        words = cells[name]
        if slice(words, 1, 1) = "="
            add name to waiting
        else if number(words) = nothing
            answers[name] = words
        else
            answers[name] = number(words)
        end
    end
    while length(waiting) > 0
        later = []
        for each name in waiting
            try
                answers[name] = work_out(slice(cells[name], 2))
            catch problem
                if problem = "wait"
                    add name to later
                else
                    answers[name] = {problem: problem}
                end
            end
        end
        if length(later) = length(waiting)
            for each name in later
                answers[name] = {problem: "goes round in a circle"}
            end
            later = []
        end
        waiting = later
    end
end

function draw_cell(col, row)
    x = grid_left + (col - 1) * WIDTH
    y = grid_top + (row - 1) * HEIGHT
    name = cell_name(col, row)
    box(x + 1, y + 1, WIDTH - 1, HEIGHT - 1, "white")
    if has(answers, name)
        value = answers[name]
        if type(value) = "record"
            write(x + 5, y + 3, "problem", "red")
        else if type(value) = "number"
            words = fit(value, WIDTH - 10)
            write(x + WIDTH - 5 - textwidth(words), y + 3, words, "black")
        else
            write(x + 5, y + 3, fit(value, WIDTH - 10), "black")
        end
    end
end

function draw_top()
    name = cell_name(here_col, here_row)
    box(0, 0, grid_left + COLS * WIDTH + 12, grid_top - 22, "face")
    field(8, 8, 46, 26, "face")
    write(16, 13, name, "black")
    field(60, 8, 400, 26)
    words = ""
    if typing
        words = typed + "_"
    else if has(cells, name)
        words = cells[name]
    end
    write(67, 13, tail(words, 384), "black")
    button(468, 7, 46, 28, "Save")
    button(518, 7, 46, 28, "Open")
    button(568, 7, 42, 28, "New")
    button(614, 7, 50, 28, "Chart", charting)
end

function draw()
    clear()
    draw_top()
    box(grid_left, grid_top, COLS * WIDTH + 1, ROWS * HEIGHT + 1, "lightgray")
    for col from 1 to COLS
        panel(grid_left + (col - 1) * WIDTH, grid_top - 21, WIDTH, 21)
        write(grid_left + (col - 1) * WIDTH + 34, grid_top - 18, char(64 + col), "black")
    end
    for row from 1 to ROWS
        panel(6, grid_top + (row - 1) * HEIGHT, grid_left - 6, HEIGHT)
        write(13, grid_top + (row - 1) * HEIGHT + 3, row, "black")
        for col from 1 to COLS
            draw_cell(col, row)
        end
    end
    draw_choice("logo")
    draw_note()
    if charting
        draw_chart()
    end
end

function draw_choice(color)
    x = grid_left + (here_col - 1) * WIDTH
    y = grid_top + (here_row - 1) * HEIGHT
    outline(x, y, WIDTH + 1, HEIGHT + 1, color)
    inner = "white"
    if color = "logo"
        inner = color
    end
    outline(x + 1, y + 1, WIDTH - 1, HEIGHT - 1, inner)
end

function draw_note()
    y = grid_top + ROWS * HEIGHT + 6
    box(0, y, grid_left + COLS * WIDTH + 12, 24, "face")
    name = cell_name(here_col, here_row)
    words = note
    color = "darkgray"
    if has(answers, name)
        if type(answers[name]) = "record"
            words = name + ": the formula " + answers[name].problem
            color = "red"
        end
    end
    write(10, y + 3, words, color)
end

function go(col, row)
    draw_choice("lightgray")
    here_col = min(max(col, 1), COLS)
    here_row = min(max(row, 1), ROWS)
    draw_choice("logo")
    draw_top()
    draw_note()
end

function finish()
    if not typing
        return
    end
    typing = false
    name = cell_name(here_col, here_row)
    kept = {}
    for each old in cells
        if old != name
            kept[old] = cells[old]
        end
    end
    if trim(typed) != ""
        kept[name] = trim(typed)
    end
    cells = kept
    recalculate()
    draw()
end

function save_sheet()
    if file_name = ""
        file_name = ask_file("Save as? (a name like costs)", ".sheet")
        if file_name = ""
            return
        end
    end
    lines = []
    for each name in cells
        add name + " " + cells[name] to lines
    end
    if save(file_name, join(lines, char(10)))
        note = "Saved in Documents as " + file_name + "."
    else
        note = "It could not be saved."
    end
    draw_note()
end

function open_sheet()
    names = []
    for each f in files()
        if contains(lower(f), ".sheet")
            add f to names
        end
    end
    if length(names) = 0
        note = "There are no saved sheets in Documents yet."
        draw_note()
        return
    end
    name = ask_file("Open which? " + fit(join(names, ", "), 420), ".sheet")
    if name = ""
        return
    end
    words = load(name)
    if words = nothing
        note = "There is no sheet with that name."
        draw_note()
        return
    end
    file_name = name
    cells = {}
    for each entry in split(words, char(10))
        gap = find(entry, " ")
        if gap > 2
            if place_of(slice(entry, 1, gap - 1)) != nothing
                cells[slice(entry, 1, gap - 1)] = trim(slice(entry, gap + 1))
            end
        end
    end
    note = "Opened " + file_name + "."
    recalculate()
    draw()
end

# Bars for the numbers in the chosen column. The words come from the column before it.
function draw_chart()
    wide = COLS * WIDTH
    tall = ROWS * HEIGHT
    field(grid_left, grid_top - 21, wide, tall + 22)
    names = []
    values = []
    for row from 1 to ROWS
        name = cell_name(here_col, row)
        if has(answers, name)
            if type(answers[name]) = "number"
                label = text(row)
                if here_col > 1
                    if has(answers, cell_name(here_col - 1, row))
                        label = cells[cell_name(here_col - 1, row)]
                    end
                end
                add label to names
                add answers[name] to values
            end
        end
    end
    if length(values) = 0
        write(grid_left + 30, grid_top + 20, "There are no numbers in column " + char(64 + here_col) + ". Press Chart, choose another column, and try again.", "darkgray")
        return
    end
    low = 0
    high = 0
    for each v in values
        low = min(low, v)
        high = max(high, v)
    end
    if low = high
        high = 1
    end
    title = "Column " + char(64 + here_col)
    if has(answers, cell_name(here_col, 1))
        if type(answers[cell_name(here_col, 1)]) = "text"
            title = answers[cell_name(here_col, 1)]
        end
    end
    write(grid_left + 16, grid_top - 12, title, "logo", "heading")
    base = grid_top + 50 + (tall - 100) * high / (high - low)
    room = (wide - 60) / length(values)
    thick = min(room * 0.7, 60)
    line(grid_left + 24, base, grid_left + wide - 24, base, "gray")
    for i from 1 to length(values)
        x = grid_left + 30 + (i - 1) * room + (room - thick) / 2
        size = (tall - 100) * abs(values[i]) / (high - low)
        y = base - size
        color = "#4A6FB5"
        if values[i] < 0
            y = base + 1
            color = "#C04A4A"
        end
        box(x, y, thick, size, color)
        words = fit(values[i], room)
        at = y - 18
        if values[i] < 0
            at = y + size + 2
        end
        write(x + (thick - textwidth(words)) / 2, at, words, "black")
        words = fit(names[i], room - 4)
        write(x + (thick - textwidth(words)) / 2, grid_top + tall - 26, words, "darkgray")
    end
end

window("Sheets", grid_left + COLS * WIDTH + 12, grid_top + ROWS * HEIGHT + 32)
draw()

when click(x, y)
    finish()
    if inside(x, y, 468, 7, 46, 28)
        save_sheet()
        draw()
    else if inside(x, y, 518, 7, 46, 28)
        open_sheet()
    else if inside(x, y, 568, 7, 42, 28)
        if length(cells) > 0
            if lower(trim(ask "Clear everything? Type yes.")) != "yes"
                return
            end
        end
        cells = {}
        file_name = ""
        recalculate()
        note = "A new sheet."
        draw()
    else if inside(x, y, 614, 7, 50, 28)
        charting = not charting
        draw()
    else if charting
        charting = false
        draw()
    else if inside(x, y, grid_left, grid_top, COLS * WIDTH, ROWS * HEIGHT)
        go((x - grid_left - (x - grid_left) % WIDTH) / WIDTH + 1, (y - grid_top - (y - grid_top) % HEIGHT) / HEIGHT + 1)
    end
end

when key(k)
    if charting
        charting = false
        draw()
        return
    end
    if k = "enter" or k = "down"
        finish()
        go(here_col, here_row + 1)
    else if k = "up"
        finish()
        go(here_col, here_row - 1)
    else if k = "tab" or (k = "right" and not typing)
        finish()
        go(here_col + 1, here_row)
    else if k = "left" and not typing
        go(here_col - 1, here_row)
    else if k = "escape"
        typing = false
        draw_top()
    else if k = "delete"
        typing = true
        typed = ""
        finish()
    else if k = "backspace"
        if not typing and has(cells, cell_name(here_col, here_row))
            typed = cells[cell_name(here_col, here_row)]
        else if not typing
            typed = ""
        end
        typing = true
        typed = type_into(typed, k, 200)
        draw_top()
    else if k = "space" or length(k) = 1
        if not typing
            typing = true
            typed = ""
        end
        typed = type_into(typed, k, 200)
        draw_top()
    end
end
