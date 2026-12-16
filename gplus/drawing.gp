# Lesson 7: drawing in a window
# The window's top-left corner is x 0, y 0. x grows to the right, y grows down.

window("My drawing", 400, 300)
clear("lightblue")

box(0, 220, 400, 80, "green")          # grass: x, y, width, height, color
circle(330, 60, 35, "yellow")          # sun: center x, center y, radius
box(100, 140, 120, 90, "white")        # house
line(90, 140, 160, 90, "darkred")      # roof
line(160, 90, 230, 140, "darkred")
line(90, 140, 230, 140, "darkred")
box(145, 180, 30, 50, "brown")         # door
write(20, 20, "Home sweet home", "black", 2)
