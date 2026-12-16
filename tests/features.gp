# G+ feature tests: each line of output is compared with tests/features.expected
say 1 / 3, 10 / 4, 2.5 * 4, -7 % 3, 7 % 3, 0.1 + 0.2
say 3 + 4 * 2, (3 + 4) * 2, -2 * -3, 100000 * 100000
say "a" + 1, 1 + "a", "x" = "x", "abc" < "abd", 5 != 6, not true
say true and false, true or false, 3 > 2 and 2 > 1
x = 10
x = x + 1
say x
l = [3, 1, 2]
l[2] = 9
say l, length(l), l[-1]
add 4 to l
remove 1 from l
say l, sort(l), reverse(l), sort(["pear", "Apple", "fig"])
say slice("Gamma Plus", 1, 5), slice([1, 2, 3, 4], 2), find("hello", "ll"), find([5, 6], 6)
say replace("one two one", "one", "1"), trim("  hi  ") + "!", upper("g+"), lower("ABC")
say split("a,b,,c", ","), split("  two   words "), join([1, 2, 3], "-")
say range(1, 5), range(3, 1), code("A"), char(66), type(3), type("t"), type([]), type({}), type(nothing)
p = {name: "Ada", age: 36}
p.age = p.age + 1
p["city"] = "London"
p.langs = ["G+"]
add "C" to p.langs
say p.name, p.age, p["city"], keys(p), has(p, "age"), has(p, "zip"), length(p)
say p
for each k in p
    say k + " -> " + text(p[k])
end
q = copy(p)
q.name = "Grace"
say p.name, q.name, p = copy(p)

function twice(f, v)
    return f(f(v))
end
function inc(n)
    return n + 1
end
say twice(inc, 5)
g = inc
say g(41), type(g), g

function make_counter()
    c = {count: 0}
    function_holder = 0
    return c
end
c = make_counter()
c.count = c.count + 1
say c

shape = {name: "square", size: 3}
function area(s)
    return s.size * s.size
end
shape.area = area
say shape.area(shape)

try
    say 1 / 0
catch problem
    say "caught:", problem
end
try
    error("my own problem")
catch e
    say "caught:", e
end
try
    say [1, 2][5]
catch e
    say "caught:", e
end
function fact(n)
    if n <= 1
        return 1
    end
    return n * fact(n - 1)
end
say fact(10), fact(15)
total = 0
for i from 1 to 10 step 3
    total = total + i
end
say total
for i from 5 to 1 step -1
    if i = 3
        skip
    end
    if i = 1
        stop
    end
    say i
end
n = 0
repeat 100 times
    n = n + 1
    if n = 7
        stop
    end
end
say n
say sqrt(2), sqrt(144), round(2.5), round(-2.5), abs(-3), min(4, 2), max(4, 2), sin(30), cos(60), sin(90)
say "line1\nline2", "tab\tend", "quote \" inside"
if 5 > 3 then
    say "then works"
end
w = ["a", ["b", "c"]]
w[2][1] = "B"
say w, w[2][2]
say contains("gamma", "mm"), contains([1, 2], 3)
use "helper.gp"
say helper_twice(21), helper_name
say save("test.txt", "saved text"), files()
say load("helper.gp") != nothing, load("missing.txt")
