# Guess the Number - a game for the console

say "I am thinking of a number from 1 to 100."
secret = random(1, 100)
tries = 0

while true
    guess = number(ask "Your guess?")
    if guess = nothing
        say "Please type a number."
        skip
    end
    tries = tries + 1
    if guess < secret
        say "Higher!"
    else if guess > secret
        say "Lower!"
    else
        say "Yes! It was", secret, "- you found it in", tries, "tries."
        stop
    end
end
