# Timer - a stopwatch with laps, and a countdown that tells you when the time is over.
# App: Tools 1.0

use "kit.gp"

counting = false
running = false
began = 0
kept = 0
laps = []
goal = 300000
rings = false

function shown_time()
    t = kept
    if running
        t = t + time() - began
    end
    if counting
        t = max(goal - t, 0)
    end
    return t
end

function clock_text(t, fine)
    seconds = whole(t / 1000)
    words = two(whole(seconds / 60) % 60) + ":" + two(seconds % 60)
    if seconds >= 3600
        words = whole(seconds / 3600) + ":" + words
    end
    if fine
        words = words + "." + whole(t % 1000 / 100)
    end
    return words
end

function draw_time()
    back = "#1B2028"
    if rings and whole(time() / 500) % 2 = 0
        back = "#C04A4A"
    end
    field(10, 46, 300, 70, back)
    words = clock_text(shown_time(), not counting)
    write(160 - textwidth(words, 3) / 2, 58, words, "#CFE8C0", 3)
end

function draw()
    clear()
    button(10, 10, 146, 28, "Stopwatch", not counting)
    button(164, 10, 146, 28, "Countdown", counting)
    draw_time()
    label = "Start"
    if running
        label = "Stop"
    end
    button(10, 126, 96, 30, label)
    button(112, 126, 96, 30, "Reset")
    if counting
        x = 10
        for each words in ["-1 m", "+1 m", "+5 m", "+10 s"]
            button(x, 166, 70, 28, words)
            x = x + 77
        end
        write(12, 208, "Set the time, then press Start.", "darkgray")
        if rings
            write(12, 208, "Set the time, then press Start.", "face")
            write(12, 208, "The time is over!", "red", "bold")
        end
    else
        button(214, 126, 96, 30, "Lap")
        field(10, 166, 300, 108)
        for i from max(length(laps) - 5, 1) to length(laps)
            write(20, 170 + (i - max(length(laps) - 5, 1)) * 17, i + ".   " + clock_text(laps[i], true), "black")
        end
    end
end

function reset()
    running = false
    rings = false
    kept = 0
    laps = []
end

function start_or_stop()
    if running
        kept = kept + time() - began
        running = false
    else
        if rings
            reset()
        end
        began = time()
        running = true
    end
end

window("Timer", 320, 284)
draw()
timer(100)

when click(x, y)
    if inside(x, y, 10, 10, 146, 28)
        counting = false
        reset()
    else if inside(x, y, 164, 10, 146, 28)
        counting = true
        reset()
    else if inside(x, y, 10, 126, 96, 30)
        start_or_stop()
    else if inside(x, y, 112, 126, 96, 30)
        reset()
    else if not counting and running and inside(x, y, 214, 126, 96, 30)
        add shown_time() to laps
    else if counting and not running and inside(x, y, 10, 166, 308, 28)
        more = [-60000, 60000, 300000, 10000][min(whole((x - 10) / 77) + 1, 4)]
        reset()
        goal = min(max(goal + more, 10000), 86400000)
    end
    draw()
end

when key(k)
    if k = "space" or k = "enter"
        start_or_stop()
    else if k = "l" and running and not counting
        add shown_time() to laps
    else if k = "r"
        reset()
    end
    draw()
end

when tick()
    if counting and running and shown_time() = 0
        running = false
        kept = goal
        rings = true
        draw()
    end
    if running or rings
        draw_time()
    end
end
