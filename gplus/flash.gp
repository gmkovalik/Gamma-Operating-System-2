# Flash Cards - learn words, dates or anything else. Cards you know come back less often.
# App: Tools 1.0
# The cards are in flash.txt in Documents: one on every line, like: bread = le pain

use "kit.gp"

file_name = "flash.txt"
cards = []
order = []
shown = 0
open_side = false
front = ""
back = ""
typing = 0
known = 0

# Every card is [front, back, how well it is known from 0 to 5].
function load_cards()
    data = load(file_name)
    if data = nothing
        data = "la casa = the house" + char(10) + "el libro = the book" + char(10) + "el agua = the water" + char(10) + "el sol = the sun"
    end
    for each entry in split(data, char(10))
        gap = find(entry, " = ")
        if gap > 1
            rest = slice(entry, gap + 3)
            level = 0
            bar = find(rest, " | ")
            if bar > 1
                stored = number(slice(rest, bar + 3))
                if stored != nothing
                    level = min(max(stored, 0), 5)
                end
                rest = slice(rest, 1, bar - 1)
            end
            add [trim(slice(entry, 1, gap - 1)), trim(rest), level] to cards
        end
    end
end

function save_cards()
    lines = []
    for each c in cards
        add c[1] + " = " + c[2] + " | " + c[3] to lines
    end
    save(file_name, join(lines, char(10)))
end

# A card that is not known gets six chances to come up, a well known one only one.
function next_card()
    open_side = false
    if length(cards) = 0
        shown = 0
        return
    end
    chances = []
    for i from 1 to length(cards)
        if i != shown or length(cards) = 1
            repeat 6 - cards[i][3] times
                add i to chances
            end
        end
    end
    shown = chances[random(1, length(chances))]
end

function middle(y, words, color, size)
    if textwidth(words, size) > 440
        size = 6
    end
    write(240 - textwidth(words, size) / 2, y, fit(words, 440), color, size)
end

function draw()
    clear()
    panel(10, 10, 460, 190)
    if shown = 0
        middle(90, "There are no cards. Add one below.", "darkgray", 6)
    else
        middle(50, cards[shown][1], "logo", 10)
        if open_side
            box(60, 102, 360, 1, "gray")
            middle(124, cards[shown][2], "black", 2)
        else
            middle(130, "Press space to turn the card", "gray", 1)
        end
        for i from 1 to 5
            color = "lightgray"
            if i <= cards[shown][3]
                color = "darkgreen"
            end
            box(16 + i * 12, 182, 9, 9, color)
        end
    end
    if open_side
        button(10, 208, 226, 30, "I knew it (Y)")
        button(244, 208, 226, 30, "Not yet (N)")
    else
        button(10, 208, 460, 30, "Turn the card")
    end
    write(12, 254, "New card", "darkgray")
    for i from 1 to 2
        field(80 + (i - 1) * 160, 248, 154, 26)
        words = [front, back][i]
        if typing = i
            words = words + "_"
        end
        write(88 + (i - 1) * 160, 253, tail(words, 138), "black")
    end
    button(400, 247, 70, 28, "Add")
    button(10, 284, 130, 28, "Remove this one")
    write(156, 290, length(cards) + " cards", "darkgray")
end

function answer(right)
    if right
        cards[shown][3] = min(cards[shown][3] + 1, 5)
    else
        cards[shown][3] = 0
    end
    save_cards()
    next_card()
end

function add_card()
    if trim(front) = "" or trim(back) = ""
        return
    end
    add [trim(front), trim(back), 0] to cards
    front = ""
    back = ""
    typing = 1
    save_cards()
    if shown = 0
        next_card()
    end
end

window("Flash Cards", 480, 322)
load_cards()
next_card()
draw()

when click(x, y)
    typing = 0
    if inside(x, y, 80, 248, 154, 26)
        typing = 1
    else if inside(x, y, 240, 248, 154, 26)
        typing = 2
    else if inside(x, y, 400, 247, 70, 28)
        add_card()
    else if shown > 0
        if inside(x, y, 10, 284, 130, 28)
            remove shown from cards
            shown = 0
            save_cards()
            next_card()
        else if inside(x, y, 10, 10, 460, 228)
            if not open_side
                open_side = true
            else if y >= 208
                answer(x < 240)
            end
        end
    end
    draw()
end

when key(k)
    if typing > 0
        if k = "enter"
            if typing = 1
                typing = 2
            else
                add_card()
            end
        else if k = "tab"
            typing = 3 - typing
        else if typing = 1
            front = type_into(front, k, 60)
        else
            back = type_into(back, k, 60)
        end
    else if shown > 0
        if not open_side and (k = "space" or k = "enter")
            open_side = true
        else if open_side and k = "y"
            answer(true)
        else if open_side and k = "n"
            answer(false)
        end
    end
    draw()
end
