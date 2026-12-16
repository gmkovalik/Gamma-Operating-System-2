# Typing - practise fast typing. It counts your speed and your mistakes.
# App: Tools 1.0

use "kit.gp"

starts = ["The old lighthouse", "A quiet engineer", "My neighbor", "The night train", "A curious fox", "The small printer", "Her brother", "The last bus"]
middles = ["carried six boxes", "waited for an hour", "found a broken clock", "crossed the frozen lake", "sang to the crowd", "opened a dusty book", "painted the wooden gate", "fixed the noisy fan"]
endings = ["before the rain began.", "behind the red barn.", "while everyone was asleep.", "without saying a word.", "near the edge of town.", "just after the bell.", "for the third time today.", "and then walked home."]
sentence = ""
typed = ""
began = 0
mistakes = 0
finished = 0
results = []

function new_sentence()
    sentence = starts[random(1, length(starts))] + " " + middles[random(1, length(middles))] + " " + endings[random(1, length(endings))]
    typed = ""
    began = 0
    mistakes = 0
    finished = 0
end

# Typing speed is counted in words of five letters.
function speed()
    spent = finished
    if spent = 0
        spent = time()
    end
    if began = 0 or spent - began < 500
        return 0
    end
    return round(length(typed) / 5 / ((spent - began) / 60000))
end

function draw()
    clear()
    write(16, 12, "Type this line:", "darkgray")
    field(10, 34, 620, 44)
    good = length(typed)
    done_w = textwidth(slice(sentence, 1, good), 6)
    if good > 0
        box(18, 42, done_w, 26, "#D9EBCB")
        write(18, 45, slice(sentence, 1, good), "darkgreen", 6)
    end
    write(18 + done_w, 45, slice(sentence, good + 1), "black", 6)
    box(18 + done_w, 70, 10, 2, "red")
    write(16, 92, "Speed: " + speed() + " words a minute", "black", 6)
    write(16, 116, "Mistakes: " + mistakes, "black", 6)
    if finished > 0
        write(330, 92, "Well done. Press Enter for the next one.", "logo", "bold")
    end
    button(520, 112, 110, 28, "Another line")
    field(10, 150, 620, 120)
    write(20, 156, "Your last lines", "darkgray")
    for i from max(length(results) - 4, 1) to length(results)
        write(20, 176 + (i - max(length(results) - 4, 1)) * 18, i + ".   " + results[i], "black")
    end
end

window("Typing", 640, 280)
new_sentence()
draw()

when click(x, y)
    if inside(x, y, 520, 112, 110, 28)
        new_sentence()
        draw()
    end
end

when key(k)
    if finished > 0
        if k = "enter"
            new_sentence()
            draw()
        end
        return
    end
    if k = "space"
        k = " "
    end
    if length(k) != 1
        return
    end
    if began = 0
        began = time()
    end
    wanted = slice(sentence, length(typed) + 1, length(typed) + 1)
    if code(k) = code(wanted)
        typed = typed + k
        if length(typed) = length(sentence)
            finished = time()
            add speed() + " words a minute, " + mistakes + " mistakes" to results
        end
    else
        mistakes = mistakes + 1
    end
    draw()
end
