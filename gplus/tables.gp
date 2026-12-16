# Times tables

n = number(ask "Which times table do you want?")
if n = nothing
    n = 7
end
for i from 1 to 12
    say i, "x", n, "=", i * n
end
