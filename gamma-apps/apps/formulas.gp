# Formulas - works out texts like "2 * (3 + x)". Sheets and Graphs use it with: use "formulas.gp"
# App: Parts 1.0
# The program that uses it must have two functions of its own:
#   named_value(name)          the value of a name like x or B4
#   named_range(first, last)   a list of the values in a range like B1:B9

formula = ""
spot = 1
BIGGEST = 1000000000

function next_sign()
    while spot <= length(formula) and slice(formula, spot, spot) = " "
        spot = spot + 1
    end
    if spot > length(formula)
        return ""
    end
    return slice(formula, spot, spot)
end

function accept(sign)
    if next_sign() = sign
        spot = spot + 1
        return true
    end
    return false
end

function read_while(allowed)
    began = spot
    while spot <= length(formula) and contains(allowed, lower(slice(formula, spot, spot)))
        spot = spot + 1
    end
    return slice(formula, began, spot - 1)
end

function need_number(value)
    if type(value) != "number"
        error("needs numbers")
    end
    return value
end

function multiply(a, b)
    if abs(a) > 1 and abs(b) > BIGGEST / abs(a)
        error("is too big")
    end
    return a * b
end

function divide(a, b)
    if b = 0
        error("divides by 0")
    end
    return a / b
end

function power(a, b)
    if b = 0.5
        if a < 0
            error("takes the root of a negative number")
        end
        return sqrt(a)
    else if b % 1 != 0 or abs(b) > 100
        error("has a power that is too hard")
    end
    result_so_far = 1
    repeat abs(b) times
        result_so_far = multiply(result_so_far, a)
    end
    if b < 0
        return divide(1, result_so_far)
    end
    return result_so_far
end

function apply(name, values)
    count = length(values)
    if name = "count"
        return count
    else if count = 0
        error("has no values")
    end
    if contains(["sum", "avg", "min", "max"], name)
        total = values[1]
        for i from 2 to count
            if name = "min"
                total = min(total, values[i])
            else if name = "max"
                total = max(total, values[i])
            else
                total = total + values[i]
            end
        end
        if name = "avg"
            return total / count
        end
        return total
    end
    if count > 1
        error("has too many values")
    end
    v = values[1]
    if name = "sqrt"
        return power(v, 0.5)
    else if name = "abs"
        return abs(v)
    else if name = "round"
        return round(v)
    end
    if abs(v) > 1000000
        error("is too big")
    end
    degrees = v * 57.2958
    if name = "sin"
        return sin(degrees)
    else if name = "cos"
        return cos(degrees)
    else if name = "tan"
        return divide(sin(degrees), cos(degrees))
    end
    error("uses an unknown function: " + name)
end

function values_inside()
    values = []
    if accept(")")
        return values
    end
    while true
        began = spot
        next_sign()
        first = read_while("abcdefghijklmnopqrstuvwxyz0123456789")
        if length(first) > 1 and accept(":")
            next_sign()
            last = read_while("abcdefghijklmnopqrstuvwxyz0123456789")
            for each v in named_range(upper(first), upper(last))
                add v to values
            end
        else
            spot = began
            add need_number(read_sum()) to values
        end
        if accept(")")
            return values
        else if not accept(",")
            error("misses a )")
        end
    end
end

function read_value()
    sign = next_sign()
    if accept("(")
        value = read_sum()
        if not accept(")")
            error("misses a )")
        end
        return value
    else if accept("-")
        return -need_number(read_power())
    else if sign = ""
        error("is not finished")
    else if contains("0123456789.", sign)
        value = number(read_while("0123456789."))
        if value = nothing
            error("has a bad number")
        end
        return value
    end
    name = read_while("abcdefghijklmnopqrstuvwxyz0123456789")
    if name = ""
        error("has a stray " + sign)
    end
    if accept("(")
        return apply(lower(name), values_inside())
    end
    return named_value(name)
end

function read_power()
    value = read_value()
    if accept("^")
        return power(need_number(value), need_number(read_power()))
    end
    return value
end

function read_product()
    value = read_power()
    while true
        if accept("*")
            value = multiply(need_number(value), need_number(read_power()))
        else if accept("/")
            value = divide(need_number(value), need_number(read_power()))
        else
            return value
        end
    end
end

function read_sum()
    value = read_product()
    while true
        if accept("+")
            value = need_number(value) + need_number(read_product())
        else if accept("-")
            value = need_number(value) - need_number(read_product())
        else
            return value
        end
        if abs(value) > 1000 * BIGGEST
            error("is too big")
        end
    end
end

# Works out a formula. Problems arrive as an error, so use it between try and catch.
function work_out(words)
    formula = words
    spot = 1
    value = read_sum()
    if next_sign() != ""
        error("has a stray " + next_sign())
    end
    return value
end
