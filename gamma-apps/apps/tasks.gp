# Tasks - a list of things to do. Type a task and press Enter. Click it when it is done.
# App: Office 1.0

use "kit.gp"

file_name = "tasks.txt"
tasks = []
typed = ""
first_shown = 1
ROOM = 13
grades = ["Later", "Soon", "Now"]
inks = ["gray", "logo", "red"]

# Every task is [done, how soon, words] and one line of the file, like: 0 2 Buy milk
function load_tasks()
    data = load(file_name)
    if data = nothing
        return
    end
    for each entry in split(data, char(10))
        if length(entry) > 4
            grade = number(slice(entry, 3, 3))
            if grade != nothing
                add [slice(entry, 1, 1) = "1", min(max(grade, 1), 3), slice(entry, 5)] to tasks
            end
        end
    end
end

function save_tasks()
    lines = []
    for each t in tasks
        done = "0 "
        if t[1]
            done = "1 "
        end
        add done + t[2] + " " + t[3] to lines
    end
    save(file_name, join(lines, char(10)))
end

# Open tasks come first, and the most urgent of those at the top.
function put_in_order()
    ordered = []
    for each done in [false, true]
        for grade from 3 to 1 step -1
            for each t in tasks
                if t[1] = done and t[2] = grade
                    add t to ordered
                end
            end
        end
    end
    tasks = ordered
end

function draw()
    clear()
    field(10, 10, 420, 28)
    words = typed + "_"
    if typed = ""
        words = "Type a new task and press Enter"
    end
    write(18, 16, tail(words, 400), "black")
    field(10, 48, 420, ROOM * 26 + 6)
    left = 0
    for each t in tasks
        if not t[1]
            left = left + 1
        end
    end
    first_shown = min(max(first_shown, 1), max(length(tasks) - ROOM + 1, 1))
    for i from first_shown to min(length(tasks), first_shown + ROOM - 1)
        t = tasks[i]
        y = 52 + (i - first_shown) * 26
        field(18, y + 3, 18, 18)
        ink = "black"
        if t[1]
            line(22, y + 12, 26, y + 17, "darkgreen")
            line(26, y + 17, 33, y + 6, "darkgreen")
            line(22, y + 13, 26, y + 18, "darkgreen")
            line(26, y + 18, 33, y + 7, "darkgreen")
            ink = "gray"
        end
        write(44, y + 4, fit(t[3], 280), ink)
        button(330, y + 1, 50, 23, grades[t[2]])
        box(332, y + 20, 46, 2, inks[t[2]])
        button(384, y + 1, 36, 23, "X")
    end
    y = 62 + ROOM * 26
    button(10, y, 140, 28, "Clear the done ones")
    button(156, y, 50, 28, "Up")
    button(212, y, 56, 28, "Down")
    write(284, y + 6, left + " still to do", "darkgray")
end

window("Tasks", 440, 62 + ROOM * 26 + 38)
load_tasks()
put_in_order()
draw()

when click(x, y)
    y_tools = 62 + ROOM * 26
    if inside(x, y, 10, 52, 420, ROOM * 26)
        i = first_shown + whole((y - 52) / 26)
        if i > length(tasks)
            return
        end
        if x >= 384
            remove i from tasks
        else if x >= 330
            tasks[i][2] = tasks[i][2] % 3 + 1
        else
            tasks[i][1] = not tasks[i][1]
        end
        put_in_order()
        save_tasks()
    else if inside(x, y, 10, y_tools, 140, 28)
        kept = []
        for each t in tasks
            if not t[1]
                add t to kept
            end
        end
        tasks = kept
        save_tasks()
    else if inside(x, y, 156, y_tools, 50, 28)
        first_shown = first_shown - ROOM
    else if inside(x, y, 212, y_tools, 56, 28)
        first_shown = first_shown + ROOM
    end
    draw()
end

when key(k)
    if k = "enter"
        if trim(typed) != ""
            insert(tasks, 1, [false, 2, trim(typed)])
            typed = ""
            put_in_order()
            save_tasks()
        end
    else if k = "pageup"
        first_shown = first_shown - ROOM
    else if k = "pagedown"
        first_shown = first_shown + ROOM
    else
        typed = type_into(typed, k, 100)
    end
    draw()
end
