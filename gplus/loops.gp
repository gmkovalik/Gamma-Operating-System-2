# Lesson 4: doing things again and again

repeat 3 times
    say "Hip hip hooray!"
end

# for counts for you: n is 1, then 2, then 3 ...
for n from 1 to 5
    say n, "x", n, "=", n * n
end

# while keeps going as long as something is true
money = 1
days = 0
while money < 1000
    money = money * 2
    days = days + 1
end
say "Doubling every day, you pass 1000 after", days, "days."
