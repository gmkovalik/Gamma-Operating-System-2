# Lesson 8: programs that react
# A "when" block runs each time something happens.

window("Click me", 360, 240)
clear()
field(10, 10, 340, 190)
write(20, 214, "Click in the white box to drop a circle.", "black")
colors = ["red", "orange", "yellow", "green", "blue", "purple"]
count = 0

when click(x, y)
    if inside(x, y, 26, 26, 308, 158)
        count = count + 1
        circle(x, y, 15, colors[random(1, length(colors))])
        say "Circles:", count
    end
end
