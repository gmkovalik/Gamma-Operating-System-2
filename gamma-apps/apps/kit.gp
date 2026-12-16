# Kit - small helpers that several apps share. Use them with: use "kit.gp"
# App: Parts 1.0

function whole(n)
    return n - n % 1
end

# Shortens a text with ... until it fits in this many dots.
function fit(words, room)
    words = text(words)
    if textwidth(words) <= room
        return words
    end
    while length(words) > 1 and textwidth(words + "...") > room
        words = slice(words, 1, length(words) - 1)
    end
    return words + "..."
end

# The last part of a text that fits, for a field where somebody is typing.
function tail(words, room)
    while length(words) > 1 and textwidth(words) > room
        words = slice(words, 2)
    end
    return words
end

# Gives back the text after a key was pressed.
function type_into(words, k, limit)
    if k = "backspace"
        return slice(words, 1, length(words) - 1)
    else if k = "space"
        k = " "
    end
    if length(k) = 1 and length(words) < limit
        return words + k
    end
    return words
end

function two(n)
    if n < 10
        return "0" + n
    end
    return text(n)
end

# Asks for a file name and adds the ending when it is missing. Gives back "" if nothing was typed.
function ask_file(question, ending)
    name = trim(ask question)
    if name = ""
        return ""
    end
    name = replace(replace(name, "/", "-"), ":", "-")
    if length(name) <= length(ending)
        return name + ending
    else if lower(slice(name, length(name) - length(ending) + 1)) != ending
        return name + ending
    end
    return name
end
