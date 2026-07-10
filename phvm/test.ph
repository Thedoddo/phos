# test.ph — phVM test program

fn fib(n) {
    if n <= 1 {
        return n
    }
    return fib(n - 1) + fib(n - 2)
}

fn fact(n) {
    if n <= 1 {
        return 1
    }
    return n * fact(n - 1)
}

# Basic arithmetic
let x = 10
let y = 20
println(x + y)

# String
let greeting = "hello from phvm"
println(greeting)

# Fibonacci
println(fib(10))

# Factorial
println(fact(10))

# While loop
let i = 0
let sum = 0
while i < 10 {
    sum = sum + i
    i = i + 1
}
println(sum)

# Array
let arr = [1, 2, 3]
arr.push(4)
arr.push(5)
println(arr[0])
println(arr[4])

# Types and conversions
let n = int("42")
let s = str(n + 1)
println(s)
