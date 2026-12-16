# Lesson 3: making decisions with if

temperature = number(ask "How warm is it outside (in degrees C)?")

if temperature > 25
    say "It's hot. Bring water!"
else if temperature > 12
    say "Nice weather for a walk."
else
    say "Wear a warm coat."
end

if temperature < 0 or temperature = 0
    say "Watch out for ice."
end
