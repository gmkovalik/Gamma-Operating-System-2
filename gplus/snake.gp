# Snake - a G+ game. Steer with the arrow keys, eat the red apples, don't bite yourself.
# App: Games 1.0

# Names shared by all the functions get a value here first.
snake = []
apple = []
dir = "right"
next_dir = "right"
score = 0
alive = true
size = 16
left = 10
top = 42
cols = 24
rows = 18

function start()
    snake = [[6, 9], [5, 9], [4, 9]]
    dir = "right"
    next_dir = "right"
    score = 0
    alive = true
    place_apple()
end

function place_apple()
    apple = [random(1, cols), random(1, rows)]
    while contains(snake, apple)
        apple = [random(1, cols), random(1, rows)]
    end
end

function cell(c, color)
    box(left + (c[1] - 1) * size, top + (c[2] - 1) * size, size - 1, size - 1, color)
end

function draw()
    clear()
    field(8, 8, 140, 24, "face")
    write(14, 12, "Score: " + score, "black")
    button(cols * size - 86 + 16, 7, 86, 26, "New game")
    field(left - 2, top - 2, cols * size + 4, rows * size + 4, "black")
    cell(apple, "red")
    for each part in snake
        cell(part, "lightgreen")
    end
    cell(snake[1], "yellow")
    if not alive
        panel(left + 70, top + 110, 244, 60)
        write(left + 92, top + 120, "Game over!", "black", 2)
        write(left + 92, top + 146, "Press space or New game.", "darkgray")
    end
end

window("Snake", cols * size + 20, rows * size + 52)
start()
draw()
timer(120)

when click(x, y)
    if inside(x, y, cols * size - 70, 7, 86, 26)
        start()
        draw()
    end
end

when key(k)
    if k = "space" and not alive
        start()
    else if k = "up" and dir != "down"
        next_dir = "up"
    else if k = "down" and dir != "up"
        next_dir = "down"
    else if k = "left" and dir != "right"
        next_dir = "left"
    else if k = "right" and dir != "left"
        next_dir = "right"
    end
end

when tick()
    if not alive
        return
    end
    dir = next_dir
    head = copy(snake[1])
    if dir = "up"
        head[2] = head[2] - 1
    else if dir = "down"
        head[2] = head[2] + 1
    else if dir = "left"
        head[1] = head[1] - 1
    else
        head[1] = head[1] + 1
    end
    # go through a wall and come back on the other side
    head[1] = (head[1] - 1) % cols + 1
    head[2] = (head[2] - 1) % rows + 1
    if contains(snake, head)
        alive = false
    else
        insert(snake, 1, head)
        if head = apple
            score = score + 1
            place_apple()
        else
            remove length(snake) from snake
        end
    end
    draw()
end
