# Prime numbers: numbers that only divide by 1 and themselves

function is_prime(n)
    if n < 2
        return false
    end
    d = 2
    while d * d <= n
        if n % d = 0
            return false
        end
        d = d + 1
    end
    return true
end

found = []
n = 2
while length(found) < 20
    if is_prime(n)
        add n to found
    end
    n = n + 1
end
say "The first 20 primes:"
say join(found, ", ")
