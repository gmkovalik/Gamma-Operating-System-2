# Solitaire - build all four suits from the ace to the king.
# App: Games 1.0
# Click a card, then click where it goes. Click it twice to send it up. Click the pile for new cards.

use "deck.gp"

TABLE = "#1E5E3C"
stock = []
waste = []
homes = []
columns = []
hidden = []
picked = []
undo = []
moves = 0
draw_three = false
gap_x = 78
left = 14
top = 46

# The game as one list of lists, so one step back is easy.
function snapshot()
    parts = []
    for each pile in [stock, waste, homes, hidden]
        add copy(pile) to parts
    end
    deep = []
    for each pile in columns
        add copy(pile) to deep
    end
    add deep to parts
    return parts
end

function remember()
    add snapshot() to undo
    if length(undo) > 100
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
    stock = old[1]
    waste = old[2]
    homes = old[3]
    hidden = old[4]
    columns = old[5]
    moves = moves + 1
end

function deal()
    cards = shuffled()
    columns = []
    hidden = []
    for i from 1 to 7
        pile = []
        repeat i times
            add cards[length(cards)] to pile
            remove length(cards) from cards
        end
        add pile to columns
        add i - 1 to hidden
    end
    stock = cards
    waste = []
    homes = [0, 0, 0, 0]
    picked = []
    undo = []
    moves = 0
end

function won()
    return homes[1] + homes[2] + homes[3] + homes[4] = 52
end

# Where the cards of a column start. Long columns move closer together.
function card_y(i, n)
    y = top + 104
    open_gap = 22
    if length(columns[i]) - hidden[i] > 11
        open_gap = 16
    end
    return y + min(n - 1, hidden[i]) * 8 + max(n - 1 - hidden[i], 0) * open_gap
end

function draw()
    clear(TABLE)
    box(0, 0, 560, 38, "face")
    button(8, 5, 84, 28, "New game")
    button(98, 5, 60, 28, "Undo")
    label = "Draw 1"
    if draw_three
        label = "Draw 3"
    end
    button(164, 5, 72, 28, label)
    button(242, 5, 84, 28, "Send up")
    words = moves + " moves"
    if won()
        words = "You won in " + words + "!"
    end
    write(340, 11, words, "black", "bold")
    if length(stock) > 0
        draw_back(left, top)
    else
        draw_place(left, top, "")
        circle(left + 32, top + 44, 16, "#2E7D52")
        circle(left + 32, top + 44, 12, TABLE)
    end
    draw_place(left + gap_x, top, "")
    if length(waste) > 0
        draw_card(left + gap_x, top, waste[length(waste)], picked = ["waste"])
    end
    for i from 1 to 4
        x = left + (i + 2) * gap_x
        if homes[i] = 0
            draw_place(x, top, suits[i])
        else
            draw_card(x, top, (i - 1) * 13 + homes[i], picked = ["home", i])
        end
    end
    for i from 1 to 7
        x = left + (i - 1) * gap_x
        if length(columns[i]) = 0
            draw_place(x, top + 104, "")
        end
        for n from 1 to length(columns[i])
            if n <= hidden[i]
                draw_back(x, card_y(i, n))
            else
                chosen = false
                if length(picked) = 3
                    chosen = picked[2] = i and n >= picked[3]
                end
                draw_card(x, card_y(i, n), columns[i][n], chosen)
            end
        end
    end
end

# What was clicked: ["stock"], ["waste"], ["home", i], ["column", i, card], or nothing.
function place_at(x, y)
    i = (x - left - (x - left) % gap_x) / gap_x + 1
    if x < left or i > 7 or (x - left) % gap_x >= card_w
        return nothing
    end
    if inside(x, y, 0, top, 560, card_h)
        if i = 1
            return ["stock"]
        else if i = 2
            return ["waste"]
        else if i >= 4
            return ["home", i - 3]
        end
        return nothing
    end
    if y < top + 104
        return nothing
    end
    count = length(columns[i])
    if count = 0
        return ["column", i, 0]
    end
    if y >= card_y(i, count) + card_h
        return nothing
    end
    for n from count to 1 step -1
        if y >= card_y(i, n)
            return ["column", i, n]
        end
    end
    return nothing
end

function taken_cards()
    if picked[1] = "waste"
        return [waste[length(waste)]]
    else if picked[1] = "home"
        return [(picked[2] - 1) * 13 + homes[picked[2]]]
    end
    return slice(columns[picked[2]], picked[3])
end

function take_away(count)
    if picked[1] = "waste"
        remove length(waste) from waste
    else if picked[1] = "home"
        homes[picked[2]] = homes[picked[2]] - 1
    else
        pile = columns[picked[2]]
        repeat count times
            remove length(pile) from pile
        end
        if hidden[picked[2]] >= length(pile)
            hidden[picked[2]] = max(length(pile) - 1, 0)
        end
    end
end

function to_home()
    cards = taken_cards()
    c = cards[1]
    if length(cards) != 1 or picked[1] = "home" or homes[suit_of(c)] != rank_of(c) - 1
        return false
    end
    remember()
    take_away(1)
    homes[suit_of(c)] = rank_of(c)
    return true
end

function to_column(i)
    cards = taken_cards()
    pile = columns[i]
    if length(pile) = 0
        if rank_of(cards[1]) != 13
            return false
        end
    else if hidden[i] >= length(pile) or not may_lie_on(cards[1], pile[length(pile)])
        return false
    end
    remember()
    take_away(length(cards))
    for each c in cards
        add c to columns[i]
    end
    return true
end

function turn_stock()
    if length(stock) = 0 and length(waste) = 0
        return
    end
    remember()
    if length(stock) = 0
        stock = reverse(waste)
        waste = []
        return
    end
    count = 1
    if draw_three
        count = min(3, length(stock))
    end
    repeat count times
        add stock[length(stock)] to waste
        remove length(stock) from stock
    end
end

# Sends everything up that can go up.
function send_up()
    going = true
    while going
        going = false
        for i from 0 to 7
            picked = []
            if i = 0
                if length(waste) > 0
                    picked = ["waste"]
                end
            else if length(columns[i]) > 0
                picked = ["column", i, length(columns[i])]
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

window("Solitaire", 560, 520)
deal()
draw()

when click(x, y)
    if y < 38
        if inside(x, y, 8, 5, 84, 28)
            deal()
        else if inside(x, y, 98, 5, 60, 28)
            picked = []
            take_back()
        else if inside(x, y, 164, 5, 72, 28)
            draw_three = not draw_three
        else if inside(x, y, 242, 5, 84, 28)
            send_up()
        end
        draw()
        return
    end
    place = place_at(x, y)
    if place = nothing
        picked = []
    else if place[1] = "stock"
        picked = []
        turn_stock()
    else if length(picked) = 0
        choose(place)
    else if place = picked
        to_home()
        picked = []
    else
        moved = false
        if place[1] = "home"
            moved = to_home()
        else if place[1] = "column"
            moved = to_column(place[2])
        end
        picked = []
        if not moved
            choose(place)
        end
    end
    draw()
end

function choose(place)
    if place[1] = "waste" and length(waste) > 0
        picked = place
    else if place[1] = "home"
        if homes[place[2]] > 0
            picked = place
        end
    else if place[1] = "column"
        if place[3] > hidden[place[2]]
            picked = place
        end
    end
end

when key(k)
    if k = "space"
        picked = []
        turn_stock()
    else if k = "backspace" or k = "u"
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
