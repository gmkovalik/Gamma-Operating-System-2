# Deck - playing cards for card games. Use it with: use "deck.gp"
# App: Parts 1.0
# A card is a number from 1 to 52: 13 spades, 13 hearts, 13 clubs and 13 diamonds.

suits = ["♠", "♥", "♣", "♦"]
ranks = ["A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"]
card_w = 64
card_h = 88

function rank_of(c)
    return (c - 1) % 13 + 1
end

function suit_of(c)
    return (c - 1 - (c - 1) % 13) / 13 + 1
end

function is_red(c)
    return suit_of(c) % 2 = 0
end

# In a column a card may lie on one that is one higher and has the other color.
function may_lie_on(c, under)
    return rank_of(under) = rank_of(c) + 1 and is_red(c) != is_red(under)
end

function shuffled()
    cards = range(1, 52)
    for i from 52 to 2 step -1
        j = random(1, i)
        c = cards[i]
        cards[i] = cards[j]
        cards[j] = c
    end
    return cards
end

function draw_card(x, y, c, chosen)
    back = "white"
    if chosen
        back = "#FFE9A8"
    end
    box(x, y, card_w, card_h, back)
    outline(x, y, card_w, card_h, "#303438")
    ink = "#1E2226"
    if is_red(c)
        ink = "#C01818"
    end
    write(x + 5, y + 2, ranks[rank_of(c)], ink, "bold")
    write(x + card_w - textwidth(suits[suit_of(c)]) - 5, y + 2, suits[suit_of(c)], ink)
    write(x + (card_w - textwidth(suits[suit_of(c)], 3)) / 2, y + 30, suits[suit_of(c)], ink, 3)
end

function draw_back(x, y)
    box(x, y, card_w, card_h, "logo")
    outline(x, y, card_w, card_h, "#303438")
    outline(x + 4, y + 4, card_w - 8, card_h - 8, "#9CB4DC")
    for i from 1 to 4
        line(x + 5, y + i * 18, x + card_w - 6, y + i * 18 - 12, "#4E74BE")
        line(x + 5, y + i * 18 - 12, x + card_w - 6, y + i * 18, "#4E74BE")
    end
end

function draw_place(x, y, words)
    outline(x, y, card_w, card_h, "#2E7D52")
    outline(x + 1, y + 1, card_w - 2, card_h - 2, "#2E7D52")
    write(x + (card_w - textwidth(words, 3)) / 2, y + 22, words, "#2E7D52", 3)
end
