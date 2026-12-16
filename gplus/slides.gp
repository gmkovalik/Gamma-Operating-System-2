# Slides - make a talk: a title and a few points on every slide, then press Show.
# App: Office 1.0
# In a show: space or a click goes on, left goes back, Escape ends it.

use "kit.gp"

slides = []
now = 1
line_at = 0
look = 1
file_name = ""
note = "Click a line to change it. Enter adds a point."
showing = false
first_name = 1
themes = [["#FFFFFF", "#1F4FA8", "#202428"], ["#16243C", "#FFD166", "#E8EEF6"], ["#F4EBDD", "#8A3B1E", "#3A2E26"], ["#1E3A2E", "#CDE7B0", "#F2F7EE"], ["#2B2B30", "#FF8A5B", "#F0F0F2"]]
theme_names = ["White", "Night", "Paper", "Forest", "Coal"]
view_x = 180
view_y = 50
view_w = 560
view_h = 350

function new_slide(heading)
    return {heading: heading, points: []}
end

function draw_slide(x, y, w, h, big)
    s = slides[now]
    theme = themes[look]
    box(x, y, w, h, theme[1])
    title_font = 2
    body_font = 6
    gap = 30
    if big
        title_font = 3
        body_font = 10
        gap = 56
    end
    middle = length(s.points) = 0 and big
    heading = s.heading
    if line_at = 0 and not big
        heading = heading + "_"
    end
    title_y = y + h / 14
    title_x = x + w / 16
    if middle
        title_y = y + h / 2 - 40
        title_x = x + (w - textwidth(heading, title_font)) / 2
    end
    write(title_x, title_y, heading, theme[2], title_font)
    if not middle
        box(x + w / 16, title_y + gap * 1.2, w * 7 / 8, 2, theme[2])
    end
    for i from 1 to length(s.points)
        line_y = title_y + gap * (i + 0.8)
        words = s.points[i]
        if line_at = i and not big
            words = words + "_"
        end
        circle(x + w / 16 + gap / 6, line_y + gap / 3, gap / 10, theme[2])
        write(x + w / 16 + gap / 2, line_y, words, theme[3], body_font)
    end
    count = now + " / " + length(slides)
    write(x + w - textwidth(count) - 12, y + h - 24, count, theme[2])
end

function draw_list()
    field(10, view_y - 2, 160, view_h + 4)
    if now < first_name
        first_name = now
    else if now > first_name + 13
        first_name = now - 13
    end
    for i from first_name to min(length(slides), first_name + 13)
        y = view_y + 3 + (i - first_name) * 24
        ink = "black"
        if i = now
            box(13, y, 154, 23, "logo")
            ink = "white"
        end
        write(18, y + 3, i + ". " + fit(slides[i].heading, 120), ink)
    end
end

function draw_edit()
    field(view_x - 2, view_y - 2, view_w + 4, view_h + 4)
    draw_slide(view_x, view_y, view_w, view_h, false)
end

function draw_note()
    box(0, view_y + view_h + 46, view_x + view_w + 10, 26, "face")
    name = file_name
    if name = ""
        name = "New talk"
    end
    write(10, view_y + view_h + 50, name + " - " + note, "darkgray")
end

function draw()
    clear()
    if showing
        draw_slide(0, 0, 960, 600, true)
        return
    end
    x = 10
    for each label in ["New", "Open", "Save", "Show"]
        button(x, 10, 80, 28, label)
        x = x + 86
    end
    button(x, 10, 120, 28, "Look: " + theme_names[look])
    x = 10
    for each label in ["Add slide", "Remove", "Earlier", "Later"]
        button(x, view_y + view_h + 10, 90, 28, label)
        x = x + 96
    end
    draw_list()
    draw_edit()
    draw_note()
end

function show(on)
    showing = on
    if on
        window("Slides", 960, 600)
    else
        window("Slides", view_x + view_w + 10, view_y + view_h + 76)
    end
    draw()
end

function start()
    slides = [new_slide("My talk"), new_slide("First idea")]
    add "Say one thing on every line" to slides[2].points
    now = 1
    line_at = 0
    first_name = 1
    file_name = ""
end

function save_talk()
    if file_name = ""
        file_name = ask_file("Save the talk as?", ".talk")
        if file_name = ""
            return
        end
    end
    lines = ["look " + look]
    for each s in slides
        add "# " + s.heading to lines
        for each p in s.points
            add "- " + p to lines
        end
    end
    if save(file_name, join(lines, char(10)))
        note = "Saved in Documents."
    else
        note = "It could not be saved."
    end
end

function open_talk()
    names = []
    for each f in files()
        if contains(lower(f), ".talk")
            add f to names
        end
    end
    if length(names) = 0
        note = "There are no saved talks in Documents yet."
        return
    end
    name = ask_file("Open which? " + fit(join(names, ", "), 420), ".talk")
    if name = ""
        return
    end
    data = load(name)
    if data = nothing
        note = "There is no talk with that name."
        return
    end
    found = []
    for each entry in split(data, char(10))
        if slice(entry, 1, 2) = "# "
            add new_slide(slice(entry, 3)) to found
        else if slice(entry, 1, 2) = "- " and length(found) > 0
            add slice(entry, 3) to found[length(found)].points
        else if slice(entry, 1, 5) = "look "
            wanted = number(slice(entry, 6))
            if wanted != nothing
                look = min(max(whole(wanted), 1), length(themes))
            end
        end
    end
    if length(found) = 0
        note = "That file has no slides in it."
        return
    end
    slides = found
    now = 1
    line_at = 0
    first_name = 1
    file_name = name
    note = "Opened."
end

function swap(other)
    if other < 1 or other > length(slides)
        return
    end
    s = slides[now]
    slides[now] = slides[other]
    slides[other] = s
    now = other
end

function go(i)
    now = min(max(i, 1), length(slides))
    line_at = 0
    if showing
        draw()
        return
    end
    draw_list()
    draw_edit()
end

start()
show(false)

when click(x, y)
    if showing
        go(now + 1)
        return
    end
    if inside(x, y, 10, 10, 344, 28)
        tool = whole((x - 10) / 86) + 1
        if tool = 1
            if lower(trim(ask "Start a new talk? Type yes. The one on the screen is gone unless it was saved.")) = "yes"
                start()
            end
        else if tool = 2
            open_talk()
        else if tool = 3
            save_talk()
        else
            show(true)
            return
        end
    else if inside(x, y, 354, 10, 120, 28)
        look = look % length(themes) + 1
    else if inside(x, y, 10, view_y + view_h + 10, 384, 28)
        tool = whole((x - 10) / 96) + 1
        if tool = 1
            insert(slides, now + 1, new_slide("New slide"))
            now = now + 1
            line_at = 0
        else if tool = 2
            if length(slides) > 1
                remove now from slides
                now = min(now, length(slides))
                line_at = 0
            end
        else if tool = 3
            swap(now - 1)
        else
            swap(now + 1)
        end
    else if inside(x, y, 10, view_y, 160, view_h)
        go(first_name + whole((y - view_y - 3) / 24))
        return
    else if inside(x, y, view_x, view_y, view_w, view_h)
        line_at = min(max(whole((y - view_y - view_h / 14 - 24) / 30), 0), length(slides[now].points))
        draw_edit()
        return
    end
    draw()
end

when key(k)
    if showing
        if k = "escape"
            show(false)
        else if k = "left" or k = "up" or k = "pageup"
            go(now - 1)
        else if k = "space" or k = "right" or k = "down" or k = "enter" or k = "pagedown"
            go(now + 1)
        end
        return
    end
    s = slides[now]
    if k = "pageup" or k = "pagedown"
        if k = "pageup"
            go(now - 1)
        else
            go(now + 1)
        end
        return
    else if k = "up"
        line_at = max(line_at - 1, 0)
    else if k = "down"
        line_at = min(line_at + 1, length(s.points))
    else if k = "enter"
        if length(s.points) < 9
            insert(s.points, line_at + 1, "")
            line_at = line_at + 1
        else
            note = "A slide has room for 9 points."
            draw_note()
        end
    else if k = "backspace" and line_at > 0
        if s.points[line_at] = ""
            remove line_at from s.points
            line_at = line_at - 1
        else
            s.points[line_at] = type_into(s.points[line_at], k, 60)
        end
    else if line_at = 0
        s.heading = type_into(s.heading, k, 36)
        draw_list()
    else
        s.points[line_at] = type_into(s.points[line_at], k, 60)
    end
    draw_edit()
end
