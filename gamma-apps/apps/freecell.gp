# FreeCell - all cards are open, and nearly every game can be won. Use the four free cells well.
# App: Games 1.0
# Click a card, then click where it goes. Click it twice to send it up, or to a free cell.

use "deck.gp"

TABLE = "#1B4F5E"
cells = []
homes = []
columns = []
picked = []
undo = []
moves = 0
note = ""
gap_x = 76
left = 12
top = 46

function remember()
    deep = []
    for each pile in columns
        add copy(pile) to deep
    end
    add [copy(cells), copy(homes), deep] to undo
    if length(undo) > 200
        remove 1 from undo
    end
    moves = moves + 1
end

function take_back()
    if length(undo) = 0
        return
    end
    old = undo[length(undo)]
    remove length(undo) from undo
    cells = old[1]
    homes = old[2]
    columns = old[3]
    moves = moves + 1
end

function deal()
    cards = shuffled()
    columns = [[], [], [], [], [], [], [], []]
    for i from 1 to 52
        add cards[i] to columns[(i - 1) % 8 + 1]
    end
    cells = [0, 0, 0, 0]
    homes = [0, 0, 0, 0]
    picked = []
    undo = []
    moves = 0
    note = ""
end

function won()
    return homes[1] + homes[2] + homes[3] + homes[4] = 52
end

function gap_of(i)
    if length(columns[i]) > 14
        return 17
    end
    return 24
end

function draw()
    clear(TABLE)
    box(0, 0, 620, 38, "face")
    button(8, 5, 84, 28, "New game")
    button(98, 5, 60, 28, "Undo")
    button(164, 5, 84, 28, "Send up")
    words = moves + " moves   " + note
    if won()
        words = "You won in " + moves + " moves!"
    end
    write(262, 11, words, "black", "bold")
    for i from 1 to 4
        x = left + (i - 1) * gap_x
        draw_place(x, top, "")
        if cells[i] > 0
            draw_card(x, top, cells[i], picked = ["cell", i])
        end
        x = left + (i + 3) * gap_x
        if homes[i] = 0
            draw_place(x, top, suits[i])
        else
            draw_card(x, top, (i - 1) * 13 + homes[i], false)
        end
    end
    for i from 1 to 8
        x = left + (i - 1) * gap_x
        if length(columns[i]) = 0
            draw_place(x, top + 104, "")
        end
        for n from 1 to length(columns[i])
            chosen = false
            if length(picked) = 3
                chosen = picked[2] = i and n >= picked[3]
            end
            draw_card(x, top + 104 + (n - 1) * gap_of(i), columns[i][n], chosen)
        end
    end
end

# How many cards may move together: one, and one more for every free cell, doubled for every empty column.
function carry(goal_is_empty)
    count = 1
    for each c in cells
        if c = 0
            count = count + 1
        end
    end
    empty = 0
    for each pile in columns
        if length(pile) = 0
            empty = empty + 1
        end
    end
    if goal_is_empty
        empty = empty - 1
    end
    repeat empty times
        count = count * 2
    end
    return count
end

# True if the cards from n to the end of a column are in order.
function in_order(i, n)
    pile = columns[i]
    for k from n to length(pile) - 1
        if not may_lie_on(pile[k + 1], pile[k])
            return false
        end
    end
    return true
end

function taken_cards()
    if picked[1] = "cell"
        return [cells[picked[2]]]
    end
    return slice(columns[picked[2]], picked[3])
end

function take_away(count)
    if picked[1] = "cell"
        cells[picked[2]] = 0
    else
        pile = columns[picked[2]]
        repeat count times
            remove length(pile) from pile
        end
    end
end

function to_home()
    cards = taken_cards()
    c = cards[1]
    if length(cards) != 1 or homes[suit_of(c)] != rank_of(c) - 1
        return false
    end
    remember()
    take_away(1)
    homes[suit_of(c)] = rank_of(c)
    return true
end

function to_cell(i)
    cards = taken_cards()
    if length(cards) != 1 or cells[i] != 0
        return false
    end
    remember()
    take_away(1)
    cells[i] = cards[1]
    return true
end

function to_free_cell()
    i = find(cells, 0)
    if i = 0 or picked[1] = "cell"
        return false
    end
    return to_cell(i)
end

function to_column(i)
    cards = taken_cards()
    pile = columns[i]
    if length(pile) > 0
        if not may_lie_on(cards[1], pile[length(pile)])
            return false
        end
    end
    if length(cards) > carry(length(pile) = 0)
        note = "Only " + carry(length(pile) = 0) + " at a time."
        return false
    end
    remember()
    take_away(length(cards))
    for each c in cards
        add c to columns[i]
    end
    return true
end

function send_up()
    going = true
    while going
        going = false
        for i from 1 to 12
            picked = []
            if i <= 4
                if cells[i] > 0
                    picked = ["cell", i]
                end
            else if length(columns[i - 4]) > 0
                picked = ["column", i - 4, length(columns[i - 4])]
            end
            if length(picked) > 0
                if to_home()
                    going = true
                    draw()
                    wait(60)
                end
            end
        end
    end
    picked = []
end

function place_at(x, y)
    i = (x - left - (x - left) % gap_x) / gap_x + 1
    if x < left or i > 8 or (x - left) % gap_x >= card_w
        return nothing
    end
    if inside(x, y, 0, top, 620, card_h)
        if i <= 4
            return ["cell", i]
        end
        return ["home", i - 4]
    else if y < top + 104
        return nothing
    end
    count = length(columns[i])
    if count = 0
        return ["column", i, 0]
    end
    if y >= top + 104 + (count - 1) * gap_of(i) + card_h
        return nothing
    end
    n = (y - top - 104 - (y - top - 104) % gap_of(i)) / gap_of(i) + 1
    return ["column", i, min(n, count)]
end

function choose(place)
    if place[1] = "cell"
        if cells[place[2]] > 0
            picked = place
        end
    else if place[1] = "column" and place[3] > 0
        if in_order(place[2], place[3])
            picked = place
        else
            note = "Those cards are not in order."
        end
    end
end

window("FreeCell", 620, 560)
deal()
draw()

when click(x, y)
    note = ""
    if y < 38
        if inside(x, y, 8, 5, 84, 28)
            deal()
        else if inside(x, y, 98, 5, 60, 28)
            picked = []
            take_back()
        else if inside(x, y, 164, 5, 84, 28)
            send_up()
        end
        draw()
        return
    end
    place = place_at(x, y)
    if place = nothing
        picked = []
    else if length(picked) = 0
        choose(place)
    else if place = picked
        if not to_home()
            to_free_cell()
        end
        picked = []
    else
        moved = false
        if place[1] = "home"
            moved = to_home()
        else if place[1] = "cell"
            moved = to_cell(place[2])
        else
            moved = to_column(place[2])
        end
        picked = []
        if not moved and note = ""
            choose(place)
        end
    end
    draw()
end

when key(k)
    note = ""
    if k = "backspace" or k = "u"
        picked = []
        take_back()
    else if k = "enter"
        send_up()
    else if k = "n"
        deal()
    else
        return
    end
    draw()
end
