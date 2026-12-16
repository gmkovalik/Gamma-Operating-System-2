# Lesson 6: making your own commands with function

function greet(person)
    say "Hello, " + person + "!"
end

function biggest(numbers)
    best = numbers[1]
    for each n in numbers
        if n > best
            best = n
        end
    end
    return best
end

greet("Ada")
greet("Grace")
say "The biggest is", biggest([4, 19, 7, 11])
