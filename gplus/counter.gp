# Tally Counter - a G+ app. Click + to count, - to go back, Reset to start again.
# App: Tools 1.0
# It uses Gamma 2's own parts: field() for the sunken display and button() for the buttons.

count = 0

function draw()
    clear()                               # Gamma 2 window gray
    field(16, 16, 268, 94)                # sunken white display
    label = text(count)
    write(150 - textwidth(label, 3) / 2, 36, label, "black", 3)
    button(16, 126, 84, 30, "-")
    button(108, 126, 84, 30, "Reset")
    button(200, 126, 84, 30, "+")
end

window("Tally Counter", 300, 172)
draw()

when click(x, y)
    if inside(x, y, 200, 126, 84, 30)
        count = count + 1
    else if inside(x, y, 16, 126, 84, 30) and count > 0
        count = count - 1
    else if inside(x, y, 108, 126, 84, 30)
        count = 0
    end
    draw()
end

when key(k)
    if k = "+" or k = "up" or k = "space"
        count = count + 1
    else if (k = "-" or k = "down") and count > 0
        count = count - 1
    end
    draw()
end
