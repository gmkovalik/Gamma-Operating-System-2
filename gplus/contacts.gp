# Contacts - an address book with a search. Click a field, type, and it is saved when you press Enter.
# App: Office 1.0

use "kit.gp"

FIELDS = ["Name", "Phone", "Email", "Address", "Birthday", "Notes"]
file_name = "contacts.txt"
people = []
chosen = 0
column = 1
search = ""
searching = false
first_shown = 1
status = ""

function load_people()
    data = load(file_name)
    if data = nothing
        return
    end
    for each entry in split(data, char(10))
        parts = split(entry, char(9))
        if length(parts) >= length(FIELDS)
            add slice(parts, 1, length(FIELDS)) to people
        end
    end
end

function save_people()
    lines = []
    for each p in people
        add join(p, char(9)) to lines
    end
    status = "Saved."
    if not save(file_name, join(lines, char(10)))
        status = "The contacts could not be saved."
    end
end

# The numbers of the people that match the search, by name.
function matches()
    names = []
    for i from 1 to length(people)
        if search = "" or contains(lower(join(people[i], " ")), lower(search))
            add lower(people[i][1]) + char(9) + i to names
        end
    end
    found = []
    for each name in sort(names)
        parts = split(name, char(9))
        add number(parts[length(parts)]) to found
    end
    return found
end

function draw_list()
    field(10, 10, 230, 26)
    words = search
    if searching
        words = words + "_"
    else if search = ""
        words = "Search"
    end
    write(18, 15, tail(words, 210), "darkgray")
    field(10, 44, 230, 324)
    found = matches()
    first_shown = min(max(first_shown, 1), max(length(found) - 12, 1))
    for i from first_shown to min(length(found), first_shown + 12)
        y = 47 + (i - first_shown) * 24
        ink = "black"
        if found[i] = chosen
            box(13, y, 224, 23, "logo")
            ink = "white"
        end
        name = people[found[i]][1]
        if name = ""
            name = "(no name)"
        end
        write(20, y + 3, fit(name, 200), ink)
    end
    if length(found) = 0
        write(20, 52, "Nobody here yet.", "gray")
    end
end

function draw_card()
    panel(252, 10, 398, 358)
    if chosen = 0
        write(280, 40, "Choose somebody, or press New person.", "darkgray")
        return
    end
    p = people[chosen]
    for i from 1 to length(FIELDS)
        y = 22 + (i - 1) * 54
        write(268, y, FIELDS[i], "darkgray")
        field(266, y + 18, 370, 26)
        words = p[i]
        if i = column and not searching
            words = words + "_"
        end
        write(274, y + 23, tail(words, 352), "black")
    end
end

function draw()
    clear()
    draw_list()
    draw_card()
    button(10, 378, 110, 28, "New person")
    button(130, 378, 110, 28, "Remove")
    button(252, 378, 56, 28, "Up")
    button(314, 378, 56, 28, "Down")
    write(384, 384, length(people) + " people. " + status, "darkgray")
end

window("Contacts", 660, 416)
load_people()
draw()

when click(x, y)
    status = ""
    if inside(x, y, 10, 10, 230, 26)
        searching = true
    else if inside(x, y, 10, 47, 230, 312)
        searching = false
        found = matches()
        i = first_shown + whole((y - 47) / 24)
        if i <= length(found)
            chosen = found[i]
            column = 1
        end
    else if inside(x, y, 10, 378, 110, 28)
        person = []
        for each f in FIELDS
            add "" to person
        end
        add person to people
        chosen = length(people)
        column = 1
        search = ""
        searching = false
    else if inside(x, y, 130, 378, 110, 28) and chosen > 0
        if lower(trim(ask "Remove " + people[chosen][1] + "? Type yes.")) = "yes"
            remove chosen from people
            chosen = 0
            save_people()
        end
    else if inside(x, y, 252, 378, 56, 28)
        first_shown = first_shown - 12
    else if inside(x, y, 314, 378, 56, 28)
        first_shown = first_shown + 12
    else if chosen > 0 and inside(x, y, 266, 22, 370, 324)
        column = min(whole((y - 22) / 54) + 1, length(FIELDS))
        searching = false
    end
    draw()
end

when key(k)
    if searching
        if k = "enter"
            searching = false
        else if k = "escape"
            search = ""
            searching = false
        else
            search = type_into(search, k, 40)
            first_shown = 1
        end
        draw_list()
        return
    else if chosen = 0
        return
    end
    if k = "enter"
        save_people()
        column = column % length(FIELDS) + 1
        draw()
    else if k = "tab" or k = "down"
        column = column % length(FIELDS) + 1
        draw_card()
    else if k = "up"
        column = (column - 2) % length(FIELDS) + 1
        draw_card()
    else
        people[chosen][column] = type_into(people[chosen][column], k, 120)
        draw_card()
    end
end
