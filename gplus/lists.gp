# Lesson 5: lists keep many things together

fruits = ["apple", "banana", "cherry"]
add "date" to fruits
say "I have", length(fruits), "fruits."
say "The first one is", fruits[1]
say "The last one is", fruits[-1]

for each fruit in fruits
    say "I like " + upper(fruit)
end

remove 2 from fruits
say "Without the banana:", join(fruits, ", ")
