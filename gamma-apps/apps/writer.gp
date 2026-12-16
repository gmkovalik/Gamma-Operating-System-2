# Writer - write letters and reports with titles, headings and lists.
# App: Office 1.1
# Files are kept as .md text in Documents. "Web page" also saves a page that the Browser can show.

use "kit.gp"

styles = ["Title", "Heading", "Text", "Bold", "Italic", "Bullet"]
marks = ["# ", "## ", "", "** ", "* ", "- "]
fonts = [10, 9, 6, 7, 8, 6]
heights = [42, 30, 21, 21, 21, 21]
tabs = ["File", "Home", "Insert"]
file_tools = ["New", "Open", "Save", "Save as", "Web page"]
symbols = ["€", "£", "©", "°", "±", "×", "÷", "½", "–", "—", "…", "•"]
months = ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"]
tab = 2
words = [""]
looks = [3]
aligns = [1]
wraps = []
rows = []
pages = 1
top = 0
par = 1
spot = 0
file_name = ""
note = "Type away. Enter starts a new line of text."
undo = []
since = 0
changed = false

view_w = 720
view_y = 136
view_h = 400
page_x = 52
page_w = 600
page_h = 848
page_gap = 14
margin = 60
bar_x = 702
desk = "#D4D6DA"
ribbon = "#F5F6F8"
edge = "#C3C7CE"

# Cuts one paragraph into lines that fit the page. Each line is [first letter, last letter].
function wrap(p)
    body = words[p]
    font = fonts[looks[p]]
    room = page_w - margin * 2 - indent(p)
    lines = []
    began = 1
    while length(body) - began + 1 > 0
        last = length(body)
        if textwidth(slice(body, began, last), font) > room
            low = began
            high = min(last, began + 200)
            while low < high
                middle = whole((low + high + 1) / 2)
                if textwidth(slice(body, began, middle), font) <= room
                    low = middle
                else
                    high = middle - 1
                end
            end
            last = low
            cut = last
            while cut > began and slice(body, cut, cut) != " "
                cut = cut - 1
            end
            if cut > began
                last = cut
            end
        end
        add [began, last] to lines
        began = last + 1
    end
    if length(lines) = 0
        add [1, 0] to lines
    end
    return lines
end

function indent(p)
    if looks[p] = 6
        return 22
    end
    return 0
end

function wrap_all()
    wraps = []
    for p from 1 to length(words)
        add wrap(p) to wraps
    end
end

# Places every line on the paper. Each row is [paragraph, line of that paragraph, distance from the top].
function lay_out()
    rows = []
    pages = 1
    y = page_gap + margin
    for p from 1 to length(wraps)
        tall = heights[looks[p]]
        for i from 1 to length(wraps[p])
            if y + tall > pages * (page_gap + page_h) - margin
                pages = pages + 1
                y = (pages - 1) * (page_gap + page_h) + page_gap + margin
            end
            add [p, i, y] to rows
            y = y + tall
        end
    end
end

function row_of(p, i)
    for r from 1 to length(rows)
        if rows[r][1] = p and rows[r][2] = i
            return r
        end
    end
    return 1
end

function most_down()
    return pages * (page_gap + page_h) + page_gap - view_h
end

function scroll_to(y)
    top = whole(max(0, min(y, most_down())))
end

# Scrolls only as far as needed to see the cursor.
function show_cursor()
    row = rows[row_of(par, cursor_line())]
    if row[3] < top + 20
        scroll_to(row[3] - 20)
    else if row[3] + heights[looks[par]] > top + view_h - 20
        scroll_to(row[3] + heights[looks[par]] + 20 - view_h)
    end
end

function cursor_line()
    lines = wraps[par]
    for i from 1 to length(lines)
        if spot <= lines[i][2] or i = length(lines)
            if spot >= lines[i][1] - 1
                return i
            end
        end
    end
    return length(lines)
end

function line_x(p, i)
    left = page_x + margin + indent(p)
    if aligns[p] = 1
        return left
    end
    spare = page_w - margin * 2 - indent(p) - textwidth(slice(words[p], wraps[p][i][1], wraps[p][i][2]), fonts[looks[p]])
    if aligns[p] = 2
        return left + whole(spare / 2)
    end
    return left + spare
end

function draw_page()
    box(0, view_y, bar_x, view_h, desk)
    for n from 1 to pages
        y = view_y + (n - 1) * (page_gap + page_h) + page_gap - top
        from_y = max(y, view_y)
        to_y = min(y + page_h, view_y + view_h)
        if to_y > from_y
            box(page_x - 1, from_y, page_w + 2, to_y - from_y, edge)
            box(page_x + 2, from_y + 2, page_w + 1, to_y - from_y, "#AEB2BA")
            box(page_x, from_y, page_w, to_y - from_y, "white")
            if y >= view_y
                box(page_x - 1, y - 1, page_w + 2, 1, edge)
            end
            if y + page_h < view_y + view_h
                write(page_x + page_w / 2 - 4, y + page_h - 34, n, "gray")
            end
        end
    end
    here = row_of(par, cursor_line())
    for r from 1 to length(rows)
        p = rows[r][1]
        tall = heights[looks[p]]
        y = view_y + rows[r][3] - top
        if y >= view_y + view_h
            stop
        end
        if y + tall > view_y
            part = wraps[p][rows[r][2]]
            font = fonts[looks[p]]
            x = line_x(p, rows[r][2])
            if looks[p] = 6 and rows[r][2] = 1
                circle(x - 12, y + 10, 3, "black")
            end
            color = "black"
            if looks[p] <= 2
                color = "logo"
            end
            write(x, y, slice(words[p], part[1], part[2]), color, font)
            if r = here
                box(x + textwidth(slice(words[p], part[1], spot), font), y + 1, 1, tall - 4, "black")
            end
        end
    end
    draw_bar()
end

function bar_tall()
    return max(24, whole(view_h * view_h / (most_down() + view_h)))
end

function draw_bar()
    box(bar_x, view_y, view_w - bar_x, view_h, "#E9EAED")
    y = view_y + whole(top * (view_h - bar_tall()) / most_down())
    box(bar_x + 4, y, 10, bar_tall(), "#9BA1AC")
end

function count_words()
    n = 0
    for each body in words
        for each w in split(body, " ")
            if trim(w) != ""
                n = n + 1
            end
        end
    end
    return n
end

function draw_bottom()
    y = view_y + view_h
    box(0, y, view_w, 24, "logo")
    page = 1 + whole((rows[row_of(par, cursor_line())][3] - page_gap) / (page_gap + page_h))
    write(12, y + 3, "Page " + page + " of " + pages, "white")
    write(112, y + 3, count_words() + " words", "white")
    write(212, y + 3, fit(note, view_w - 224), "white")
end

# A flat button for the ribbon. The one that is in use is blue.
function tool(x, y, w, h, label, on, style)
    if on
        box(x, y, w, h, "#9DB8E4")
        box(x + 1, y + 1, w - 2, h - 2, "#D5E2F7")
    else
        box(x, y, w, h, edge)
        box(x + 1, y + 1, w - 2, h - 2, "white")
    end
    down = 10
    if style = 10
        down = 16
    else if style = 9
        down = 12
    end
    write(x + whole((w - textwidth(label, style)) / 2), y + whole(h / 2) - down, label, "black", style)
end

function group(x, w, label)
    write(x + whole((w - textwidth(label)) / 2), 96, label, "gray")
    box(x + w + 7, 34, 1, 76, edge)
end

# Draws the four short lines that stand for left, middle or right.
function draw_align(x, way)
    tool(x, 34, 30, 26, "", aligns[par] = way, 6)
    for i from 0 to 3
        w = 16 - i % 2 * 6
        at = x + 7
        if way = 2
            at = at + (16 - w) / 2
        else if way = 3
            at = at + 16 - w
        end
        box(at, 41 + i * 4, w, 1, "black")
    end
end

function draw_tools()
    box(0, 0, view_w, 26, "logo")
    for i from 1 to length(tabs)
        x = 10 + (i - 1) * 70
        color = "white"
        if tab = i
            box(x, 3, 66, 23, ribbon)
            color = "logo"
        end
        write(x + whole((66 - textwidth(tabs[i])) / 2), 5, tabs[i], color)
    end
    name = file_name
    if name = ""
        name = "New text"
    end
    if changed
        name = name + " (not saved)"
    end
    name = fit(name, 300)
    write(view_w - 14 - textwidth(name), 5, name, "white")
    box(0, 26, view_w, 90, ribbon)
    box(0, 115, view_w, 1, edge)
    if tab = 1
        for i from 1 to length(file_tools)
            tool(12 + (i - 1) * 96, 40, 88, 48, file_tools[i], false, 6)
        end
    else if tab = 2
        tool(12, 34, 56, 56, "Undo", false, 6)
        group(12, 56, "Edit")
        tool(84, 34, 30, 26, "B", looks[par] = 4, 7)
        tool(118, 34, 30, 26, "I", looks[par] = 5, 8)
        tool(84, 64, 64, 26, "Bullets", looks[par] = 6, 6)
        group(84, 64, "Font")
        for i from 1 to 3
            draw_align(164 + (i - 1) * 34, i)
        end
        group(164, 98, "Paragraph")
        for i from 1 to 3
            tool(278 + (i - 1) * 142, 34, 136, 56, styles[i], looks[par] = i, fonts[i])
        end
        group(278, 420, "Styles")
    else
        tool(12, 34, 72, 56, "Date", false, 6)
        tool(90, 34, 72, 56, "Time", false, 6)
        group(12, 150, "Today")
        for i from 1 to length(symbols)
            tool(178 + (i - 1) * 34, 46, 30, 30, symbols[i], false, 6)
        end
        group(178, 404, "Symbols")
    end
    box(0, 116, view_w, 20, desk)
    box(page_x, 119, page_w, 14, "#EDEEF1")
    box(page_x + margin, 119, page_w - margin * 2, 14, "white")
    for i from 0 to 12
        x = page_x + margin + i * 40
        if i % 2 = 0 and i > 0
            write(x - textwidth(i / 2, "small") / 2, 118, i / 2, "gray", "small")
        else if i > 0
            box(x, 124, 1, 5, "gray")
        end
    end
end

# The paper is drawn first, so that the ribbon covers the lines that are half out of sight.
function draw()
    lay_out()
    draw_page()
    draw_tools()
    draw_bottom()
end

function starts_with(body, mark)
    return mark != "" and length(body) >= length(mark) and slice(body, 1, length(mark)) = mark
end

# A text that begins like one of our own marks gets a \ in front, so that it is read back as it was typed.
function guard(body)
    for each mark in ["# ", "## ", "** ", "* ", "- ", "-> ", "->> ", "\\"]
        if starts_with(body, mark)
            return "\\" + body
        end
    end
    return body
end

function as_text()
    lines = []
    for p from 1 to length(words)
        add marks[looks[p]] + ["", "-> ", "->> "][aligns[p]] + guard(words[p]) to lines
    end
    return join(lines, char(10))
end

function from_text(data)
    words = []
    looks = []
    aligns = []
    for each entry in split(data, char(10))
        look = 3
        for each i in [2, 1, 4, 5, 6]
            if look = 3 and starts_with(entry, marks[i])
                look = i
            end
        end
        body = slice(entry, length(marks[look]) + 1)
        way = 1
        if starts_with(body, "->> ")
            way = 3
            body = slice(body, 5)
        else if starts_with(body, "-> ")
            way = 2
            body = slice(body, 4)
        end
        if starts_with(body, "\\")
            body = slice(body, 2)
        end
        add body to words
        add look to looks
        add way to aligns
    end
    if length(words) = 0
        words = [""]
        looks = [3]
        aligns = [1]
    end
    par = 1
    spot = 0
    top = 0
    wrap_all()
end

function remember()
    add [as_text(), par, spot] to undo
    if length(undo) > 40
        remove 1 from undo
    end
    since = 0
end

function change()
    changed = true
    since = since + 1
end

function take_back()
    if length(undo) = 0
        note = "There is nothing to undo."
        return
    end
    old = undo[length(undo)]
    remove length(undo) from undo
    from_text(old[1])
    par = old[2]
    spot = old[3]
    changed = true
    since = 0
end

function save_text(new_name)
    if file_name = "" or new_name
        name = ask_file("Save as? (a name like letter)", ".md")
        if name = ""
            return
        end
        file_name = name
    end
    if save(file_name, as_text())
        changed = false
        note = "Saved in Documents."
    else
        note = "It could not be saved."
    end
end

function open_text()
    names = []
    for each f in files()
        if contains(lower(f), ".md") or contains(lower(f), ".txt")
            add f to names
        end
    end
    if length(names) = 0
        note = "There are no texts in Documents yet."
        return
    end
    name = trim(ask "Open which? " + fit(join(names, ", "), 420))
    if name = ""
        return
    end
    data = load(name)
    if data = nothing
        name = name + ".md"
        data = load(name)
    end
    if data = nothing
        note = "There is no file with that name."
        return
    end
    undo = []
    from_text(data)
    file_name = name
    changed = false
    note = "Opened."
end

function escape(body)
    return replace(replace(replace(body, "&", "&amp;"), "<", "&lt;"), ">", "&gt;")
end

function web_page()
    name = "text.html"
    if file_name != ""
        name = replace(replace(file_name, ".md", ""), ".txt", "") + ".html"
    end
    starts = ["h1", "h2", "p", "p", "p", "li"]
    inner = ["", "", "", "<b>", "<i>", ""]
    ends = ["</h1>", "</h2>", "</p>", "</b></p>", "</i></p>", "</li>"]
    lines = ["<html><head><title>" + escape(name) + "</title></head><body>"]
    listing = false
    sides = ["", " style='text-align:center'", " style='text-align:right'"]
    for p from 1 to length(words)
        if looks[p] = 6 and not listing
            add "<ul>" to lines
        else if looks[p] != 6 and listing
            add "</ul>" to lines
        end
        listing = looks[p] = 6
        add "<" + starts[looks[p]] + sides[aligns[p]] + ">" + inner[looks[p]] + escape(words[p]) + ends[looks[p]] to lines
    end
    if listing
        add "</ul>" to lines
    end
    add "</body></html>" to lines
    if save(name, join(lines, char(10)))
        note = "Saved as " + name + ". Open it from Documents."
    else
        note = "The page could not be saved."
    end
end

function new_text()
    if changed
        if lower(trim(ask "This text is not saved. Type yes to leave it behind.")) != "yes"
            return
        end
    end
    from_text("")
    undo = []
    file_name = ""
    changed = false
    note = "Type away. Enter starts a new line of text."
end

# Moves the cursor one line up or down and keeps it at about the same place.
function move_line(way)
    lay_out()
    here = row_of(par, cursor_line())
    there = here + way
    if there < 1 or there > length(rows)
        return
    end
    part = wraps[par][rows[here][2]]
    x = line_x(par, rows[here][2]) + textwidth(slice(words[par], part[1], spot), fonts[looks[par]])
    place(rows[there][1], rows[there][2], x)
end

function place(p, i, x)
    part = wraps[p][i]
    at = part[1] - 1
    left = line_x(p, i)
    while at < part[2] and left + textwidth(slice(words[p], part[1], at + 1), fonts[looks[p]]) <= x + 3
        at = at + 1
    end
    par = p
    spot = at
end

function type_text(added)
    body = words[par]
    front = ""
    if spot > 0
        front = slice(body, 1, spot)
    end
    words[par] = front + added + slice(body, spot + 1)
    spot = spot + length(added)
    wraps[par] = wrap(par)
    change()
end

function set_look(look)
    remember()
    if looks[par] = look
        look = 3
    end
    looks[par] = look
    wraps[par] = wrap(par)
    change()
end

function use_file(x, y)
    if y < 40 or y >= 88 or x < 12 or (x - 12) % 96 >= 88
        return
    end
    n = whole((x - 12) / 96) + 1
    if n = 1
        new_text()
    else if n = 2
        open_text()
    else if n = 3
        save_text(false)
    else if n = 4
        save_text(true)
    else if n = 5
        web_page()
    end
end

function use_home(x, y)
    if inside(x, y, 12, 34, 56, 56)
        take_back()
    else if inside(x, y, 84, 34, 30, 26)
        set_look(4)
    else if inside(x, y, 118, 34, 30, 26)
        set_look(5)
    else if inside(x, y, 84, 64, 64, 26)
        set_look(6)
    else if inside(x, y, 164, 34, 98, 26)
        remember()
        aligns[par] = whole((x - 164) / 34) + 1
        change()
    else if inside(x, y, 278, 34, 420, 56)
        set_look(whole((x - 278) / 142) + 1)
    end
end

function use_insert(x, y)
    if inside(x, y, 12, 34, 72, 56)
        remember()
        type_text(day() + " " + months[month()] + " " + year())
    else if inside(x, y, 90, 34, 72, 56)
        remember()
        type_text(two(hour()) + ":" + two(minute()))
    else if inside(x, y, 178, 46, length(symbols) * 34, 30)
        remember()
        type_text(symbols[whole((x - 178) / 34) + 1])
    end
end

function use_bar(y)
    scroll_to((y - view_y - bar_tall() / 2) * most_down() / (view_h - bar_tall()))
end

window("Writer", view_w, view_y + view_h + 24)
wrap_all()
draw()

when click(x, y)
    if x >= bar_x and y >= view_y
        use_bar(y)
        draw()
        return
    end
    if y < 26
        if x >= 10 and x < 10 + length(tabs) * 70
            tab = whole((x - 10) / 70) + 1
        end
    else if y < 116
        if tab = 1
            use_file(x, y)
        else if tab = 2
            use_home(x, y)
        else
            use_insert(x, y)
        end
        lay_out()
        show_cursor()
    else if inside(x, y, 0, view_y, bar_x, view_h)
        for r from 1 to length(rows)
            p = rows[r][1]
            if y < view_y + rows[r][3] - top + heights[looks[p]] or r = length(rows)
                place(p, rows[r][2], x)
                stop
            end
        end
    end
    draw()
end

when drag(x, y)
    if x >= bar_x - 20 and y >= view_y
        use_bar(y)
        draw()
    end
end

when key(k)
    body = words[par]
    if k = "left"
        if spot > 0
            spot = spot - 1
        else if par > 1
            par = par - 1
            spot = length(words[par])
        end
    else if k = "right"
        if spot < length(body)
            spot = spot + 1
        else if par < length(words)
            par = par + 1
            spot = 0
        end
    else if k = "up"
        move_line(-1)
    else if k = "down"
        move_line(1)
    else if k = "pageup" or k = "pagedown"
        way = 1
        if k = "pageup"
            way = -1
        end
        repeat 12 times
            move_line(way)
        end
    else if k = "home"
        spot = wraps[par][cursor_line()][1] - 1
    else if k = "end"
        spot = wraps[par][cursor_line()][2]
    else if k = "enter"
        remember()
        look = looks[par]
        if look <= 2
            look = 3
        end
        if body = "" and looks[par] = 6
            looks[par] = 3
        else
            insert(words, par + 1, slice(body, spot + 1))
            insert(looks, par + 1, look)
            insert(aligns, par + 1, aligns[par])
            words[par] = slice(body, 1, spot)
            if spot = 0
                words[par] = ""
            end
            insert(wraps, par + 1, wrap(par + 1))
            par = par + 1
            spot = 0
        end
        if par > 1
            wraps[par - 1] = wrap(par - 1)
        end
        wraps[par] = wrap(par)
        change()
    else if k = "backspace" or k = "delete"
        if k = "delete"
            if spot < length(body)
                spot = spot + 1
            else if par < length(words)
                par = par + 1
                spot = 0
                body = words[par]
            else
                return
            end
        end
        if spot > 0
            if since > 20
                remember()
            end
            words[par] = cut_out(body, spot)
            spot = spot - 1
        else if par > 1
            remember()
            spot = length(words[par - 1])
            words[par - 1] = words[par - 1] + body
            remove par from words
            remove par from looks
            remove par from aligns
            remove par from wraps
            par = par - 1
        else
            return
        end
        wraps[par] = wrap(par)
        change()
    else if k = "space" or length(k) = 1
        if since > 20 or length(undo) = 0
            remember()
        end
        if k = "space"
            k = " "
        end
        type_text(k)
    else
        return
    end
    lay_out()
    show_cursor()
    draw()
end

function cut_out(body, at)
    front = ""
    if at > 1
        front = slice(body, 1, at - 1)
    end
    return front + slice(body, at + 1)
end
