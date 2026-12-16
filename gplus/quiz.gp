# A small quiz. Add your own questions to the lists!

questions = ["What is 7 x 8?", "What color do you get from blue and yellow?", "How many legs does a spider have?"]
answers = ["56", "green", "8"]
score = 0

for i from 1 to length(questions)
    reply = ask questions[i]
    if lower(reply) = answers[i]
        say "Right!"
        score = score + 1
    else
        say "Not quite - it's " + answers[i] + "."
    end
end
say "You got", score, "out of", length(questions)
