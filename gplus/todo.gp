# To-Do List - a console G+ app that keeps your list in a file between runs.
# It uses records, lists, try/catch and the files in Documents.

file = "todo.txt"
items = []

function load_list()
    saved = load(file)
    if saved = nothing
        return []
    end
    list = []
    for each line in split(saved, "\n")
        if trim(line) != ""
            parts = split(line, "|")
            add {done: parts[1] = "x", what: parts[2]} to list
        end
    end
    return list
end

function save_list()
    lines = []
    for each item in items
        mark = " "
        if item.done
            mark = "x"
        end
        add mark + "|" + item.what to lines
    end
    save(file, join(lines, "\n"))
end

function show()
    if length(items) = 0
        say "Your list is empty."
    end
    for i from 1 to length(items)
        box = "[ ]"
        if items[i].done
            box = "[x]"
        end
        say i, box, items[i].what
    end
end

items = load_list()
say "To-Do List. Commands: add, done, remove, list, quit"
show()
while true
    command = lower(trim(ask ">"))
    if command = "quit" or command = "q"
        stop
    else if command = "add"
        add {done: false, what: ask "What do you need to do?"} to items
    else if command = "done" or command = "remove"
        try
            n = number(ask "Which number?")
            if command = "done"
                items[n].done = true
            else
                remove n from items
            end
        catch problem
            say "Sorry: " + problem
        end
    else if command != "list"
        say "Try: add, done, remove, list or quit"
        skip
    end
    save_list()
    show()
end
say "Bye! Your list is saved in Documents as " + file
