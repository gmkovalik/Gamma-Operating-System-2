# Convert - changes one unit into others: lengths, weights, temperatures and more.
# App: Tools 1.0

use "kit.gp"

# Every kind has its units, each with its size in one small unit that they share.
kinds = ["Length", "Weight", "Volume", "Speed", "Area", "Time", "Data", "Warmth"]
units = [[["meters", 100], ["kilometers", 100000], ["centimeters", 1], ["inches", 2.54], ["feet", 30.48], ["yards", 91.44], ["miles", 160934.4]],
         [["kilograms", 1000], ["grams", 1], ["tonnes", 1000000], ["pounds", 453.5924], ["ounces", 28.3495], ["stones", 6350.2932]],
         [["liters", 1000], ["milliliters", 1], ["cubic meters", 1000000], ["US gallons", 3785.4118], ["US pints", 473.1765], ["US cups", 236.5882], ["UK gallons", 4546.09]],
         [["km per hour", 1000], ["meters per second", 3600], ["miles per hour", 1609.344], ["knots", 1852]],
         [["square meters", 10000], ["hectares", 100000000], ["acres", 40468564.224], ["square feet", 929.0304], ["square miles", 25899881103.36]],
         [["minutes", 1], ["hours", 60], ["days", 1440], ["weeks", 10080], ["years", 525960]],
         [["megabytes", 8000], ["gigabytes", 8000000], ["terabytes", 8000000000], ["kilobytes", 8], ["megabits", 1000]],
         [["Celsius", 1], ["Fahrenheit", 1], ["Kelvin", 1]]]
kind = 1
unit = 1
typed = "1"
untouched = true

function worked_out(amount, i)
    if kind = 8
        celsius = amount
        if unit = 2
            celsius = (amount - 32) * 5 / 9
        else if unit = 3
            celsius = amount - 273.15
        end
        if i = 2
            return celsius * 9 / 5 + 32
        else if i = 3
            return celsius + 273.15
        end
        return celsius
    end
    first = units[kind][unit][2]
    second = units[kind][i][2]
    if first < second
        return amount / (second / first)
    else if abs(amount) > 100000000000000 / (first / second)
        return "too big"
    end
    return amount * (first / second)
end

function draw()
    clear()
    for i from 1 to length(kinds)
        button(10, 10 + (i - 1) * 34, 100, 28, kinds[i], i = kind)
    end
    field(124, 10, 190, 34)
    write(134, 15, tail(typed + "_", 170), "black", 9)
    write(326, 20, units[kind][unit][1], "logo", "bold")
    write(124, 52, "Type a number. Click a unit to change from that one.", "darkgray")
    amount = number(typed)
    for i from 1 to length(units[kind])
        y = 76 + (i - 1) * 28
        field(124, y, 356, 26, "face")
        ink = "black"
        if i = unit
            box(126, y + 2, 352, 22, "logo")
            ink = "white"
        end
        write(134, y + 5, units[kind][i][1], ink)
        words = "-"
        if amount != nothing
            words = text(worked_out(amount, i))
        end
        write(470 - textwidth(words), y + 5, words, ink)
    end
end

window("Convert", 494, 290)
draw()

when click(x, y)
    if inside(x, y, 10, 10, 100, 272)
        kind = min(whole((y - 10) / 34) + 1, length(kinds))
        unit = 1
    else if inside(x, y, 124, 76, 356, length(units[kind]) * 28)
        unit = whole((y - 76) / 28) + 1
    end
    draw()
end

when key(k)
    if k = "down"
        unit = unit % length(units[kind]) + 1
    else if k = "up"
        unit = (unit - 2) % length(units[kind]) + 1
    else if k = "tab"
        kind = kind % length(kinds) + 1
        unit = 1
    else if k = "backspace" or k = "." or k = "-" or contains("0123456789", k)
        if untouched and k != "backspace"
            typed = ""
        end
        untouched = false
        typed = type_into(typed, k, 14)
    end
    draw()
end
