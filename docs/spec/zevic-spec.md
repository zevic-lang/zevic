# Zevic Language Specification

Oct 27, 2026 · @荒木知也

## Overview and design principles

Zevic is a small, easy-to-write native language that can use C code as it is. This document is the language specification and records all the design decisions.

### Goals

- Call C libraries and sources without any bridge (`extern "C"`, `zevic app.zev b.c`)
- Readability close to C# (`class`, `interface`, `enum` and `match`, interpolated strings)
- Little to learn. As far as possible there is only one way to write the same thing
- Emit LLVM IR and let `clang` produce the machine code. The linker and cross-compilation are left to `clang`
- Write the compiler in Zevic itself (self-hosting) in the future
- Provide everything from building to formatting with `zevic` (the compiler), `zevpm` (the package manager) and `zevfmt` (the formatter)

### Non-goals

- A full low-level mode for writing an OS or a kernel (`unsafe` blocks with manual memory exist, see "Manual memory"; a `NoGC` mode has been moved to future considerations)
- Inheritance (only `interface`s and composition are used)
- Macros (variadic arguments are covered by `params`; if needed, to be considered after self-hosting)
- Function overloading, default arguments and named arguments
- Operator overloading (except `==` and ordering comparisons)

### Design principles

- Types are never omitted (variables, parameters, fields and return values). There are no implicit type conversions.
- A capital first letter means public, a small first letter means private
- `this` cannot be omitted. The conditions of `if`, `while`, `for` and `match` are enclosed in parentheses, and `{}` is mandatory
- `if` and `match` are expressions and can return values
- Failures that are part of normal processing are handled with `Result` and `?`, and bugs in the program with `Panic`
- "Nothing" is expressed with `Option`, not `null`
- Memory is managed automatically (GC)

### Name

- The name of the language is "Zevic" (pronounced "ZEV-ik"), and the extension is `.zev`. The name is final.
- Things derived from the name: the command names (`zevic`, `zevpm`, `zevfmt`), the root of the standard library (`Zevic.*`), `zevic.toml`, environment variables (such as `ZEVIC_HOME`) and the GitHub organization (`zevic-lang`)

### How to read this document

- Code examples use fixed-width type names (`I32`, `I64`, `F64` and so on).
- Things marked "decision" are settled; things marked "future" or "undecided" are not. The list of undecided items is in the chapter "Open questions and future considerations".
- For the numbers of the implementation order (1 to 7), see the chapter "Implementation plan".

## Lexical structure

The source is UTF-8 text, and the tokens are identifiers, reserved words, literals and symbols. Tokens are separated by whitespace and comments.

### Character encoding and whitespace

- UTF-8. A BOM is ignored. Both `LF` and `CRLF` newlines can be read, and `zevfmt` normalizes them to `LF`.
- Whitespace (spaces and tabs) separates tokens, and indentation has no meaning.

### Newlines and the end of statements

A newline ends a statement. With `;` you can write several statements on one line. In the following cases a statement continues after a newline:

- the line ends with a binary operator (`+ - * / % & | ^ << >> && || == != < > <= >=`), `,`, `(`, `[`, `{`, `=`, `=>`, `->` or `.`
- the next line starts with `.`, `&&` or `||`
- inside `( )` and `[ ]` (newlines are always ignored there)

When the next line starts with `-` or `(`, it is not taken as a continuation (so that a `-b` on the next line is not mistaken for a subtraction).

```
let total: I64 = nums
    .Filter((x: I32) => x > 0)
    .Map((x: I32) => x.ToI64())
    .Sum()

if (a > 0 &&
    b > 0) { ... }

let a: I32 = 1; let b: I32 = 2
```

### Comments

```
// a line comment
/* a block comment /* that can be nested */ */
/// a documentation comment (attached to the next declaration; for a future zevdoc)
```

Comments are not thrown away by the lexer but kept in the syntax tree (so that `zevfmt` does not delete them).

### Identifiers

- ASCII letters and digits and `_`. The first character is a letter or `_`. Upper and lower case are distinguished.
- Public names are `UpperCamelCase`; private names, local variables and parameters are `lowerCamelCase`.
- Only `_` means "anything" in a pattern.
- To use a reserved word as an identifier, enclose it in backquotes (`` `type` ``). This is needed to handle names such as `type` and `in` that appear in C headers.

### Reserved words (30)

They cannot be used as identifiers. They are all in lower case; only `Self` is capitalized.

| Category | Words |
| --- | --- |
| Declarations | `module` `import` `as` `fn` `let` `mut` |
| Types | `class` `struct` `enum` `interface` `static` `Self` |
| C interop | `extern` `export` |
| Control | `if` `else` `while` `loop` `for` `in` `is` `match` `return` `break` `continue` `defer` |
| Asynchronous | `async` `await` |
| Values | `true` `false` `this` |

The `"C"` after `extern` and `export` is not a keyword but a string literal.

### Contextual keywords

They have a meaning only in their position, and can be used as identifiers elsewhere.

- `params`: at the start of a parameter declaration
- `test`: at the top level of a module, directly before a string literal

### Words reserved for the future

They cannot be used now: `macro`, `type`, `where`, `const`, `yield`, `impl`, `union`, `volatile`, `pub`, `try` and `null`.

They are kept for what may come: `union` (C unions), `volatile` (reads and writes that must not be optimized away, with `unsafe`), `pub` (finer control of visibility), `try` (a form next to `?`). More words can be added before 1.0 and not after. To use one as a name today, enclose it in backquotes.

### Reserved names

They are not keywords, but defining the same name at the top level of a module is an error.

- The prelude: `I8` `I16` `I32` `I64` `U8` `U16` `U32` `U64` `F32` `F64` `Bool` `Char` `String` `Unit` `Array` `Map` `Option` `Result` `Error` `ErrorKind` `StringBuilder` `Some` `None` `Ok` `Err` `Panic` `Same`
- Special method names: `Init` (the constructor) and `New` (a function generated by the compiler; defining it yourself is an error)

### Literals

**Integers**

```
123    1_000_000    0xFF    0b1010    0o17
255_U8    10_I64         // only when specifying the type, add _ and the type name
```

- `_` can be written only between digits (at the start, at the end or doubled is an error). Prefixes are lower case only.
- An octal number starting with 0, such as `017`, is an error.
- The type is decided by the context (`let x: U8 = 200`). Without context it is `I64`. Going out of range is a compile error.
- A negative number is a prefix `-` and an integer. As in `let x: I8 = -128`, it can be written up to the end of the range.

**Decimals**

```
1.5    2.0    1e10    1.5e-3    1_000.5    1.5_F32
```

- Digits are needed on both sides of `.` (`1.` and `.5` are errors). With an exponent it is a decimal even without a decimal point.
- The type is decided by the context, and is `F64` without one. `NaN` and infinity are `F64.NaN` and `F64.Infinity`.
- A `.` after digits is a decimal point only when digits follow it. `1.ToString()` is a method call, and `1..10` is a range.

**Booleans and Unit**

```
true    false    ()          // () is the value of Unit
```

**Characters and bytes**

```
'a'    '\n'    '\u{1F600}'    'あ'
b'a'    b'\n'    b'\xFF'      // a U8 byte (ASCII and \xNN)
```

- A `Char` is one Unicode character (`'ab'` is an error).
- `b'...'` is a `U8`. It is used when scanning source (`s.ByteAt(i) == b'a'`) and for C interop.

**Strings**

```
"hello"    "tab\there"    "quote: \""    "x = ${x}"    "price: \${1}"
```

- The usable `\` escapes are `\n` `\r` `\t` `\\` `\"` `\'` `\0` `\$` `\u{...}`, and `\xNN` (only 00 to 7F; a string is always valid UTF-8).
- A string may be written inside an interpolation `${expression}` (`"a ${f("b")} c"`). A format can follow a `:` in it: `${x:8.2}`, `${n:05}`, `${flags:08b}`, `${name:-10}`. It is the format of `Printf` without the `%` (flags, a width, a precision, and a letter that can be left out: `d`, `x`, `X`, `o`, `b`, `f`, `e`, `g`, `s`, `c`, `t` or `v`); `${x:5.2}` is the same as `Text.Format("%5.2v", x)`. Without a letter, the notation fits the type (`d` for an integer, `s` for a `String`, `c` for a `Char`, `t` for a `Bool`, `g` for a decimal number, and `f` if the format has a precision). The `:` is the last one outside the brackets and strings of the expression, and what follows it must be such a format; a value that is formatted must be an integer, a decimal number, a `String`, a `Char` or a `Bool`. Without a `:`, `${x}` calls `x.ToString()` as before.
- A newline cannot be written inside the quotes (to find a forgotten closing quote early).

**Multi-line strings and raw strings**

```
let text: String = """
    Hello,
      ${name}!
    """

r"C:\temp\new"          // no escapes and no interpolation
r"""
a multi-line raw string
"""
```

- A newline follows the opening `"""`. The indentation of the line with the closing `"""` is removed from all lines. The last newline is not included.
- Inside `"""`, escapes and interpolation can be used. With `r`, both are disabled.

**Collections and tuples**

```
[1, 2, 3]            // an array (an empty one: let a: Array<I32> = [])
{"a": 1, "b": 2}      // a Map (an empty one: Map.New())
(1, "x")              // a tuple
```

- The type of the elements of an array literal is decided by **the type on the left-hand side**. `let a: Array<Shape> = [Shape.Circle(1.0), Shape.Empty]` reads the elements as `Shape` (the same for `interface` types).
- Without a type on the left-hand side, it is an error unless all elements have the same type. An empty `[]` needs a type on the left-hand side.
- The same goes for `Map` literals: the types of the keys and values are decided by the type on the left-hand side.

### Symbols

`. .. ..= , ; : => -> ? ! ~ & | ^ << >> + - * / % = == != < > <= >= && || ( ) [ ] { }`, and `${` only inside strings. `@` is used only for loop labels ([proposal 0001](../proposals/0001-loop-labels.md)). `#` and `::` are not used now.

## Types

The types of Zevic are the fixed-width numeric types, `Bool`, `Char`, `String` and `Unit`, then `Array`, `Map`, `Option` and `Result`, tuples, and user-defined types (`struct`, `class` and `enum`). There are no types of undetermined width named `Int` or `Float`.

### Basic types

| Type | Meaning |
| --- | --- |
| `I8` `I16` `I32` `I64` | signed integers |
| `U8` `U16` `U32` `U64` | unsigned integers (`U8` is the byte) |
| `F32` `F64` | IEEE 754 floating point |
| `Bool` | `true` / `false` |
| `Char` | a Unicode scalar value (32 bits) |
| `String` | an immutable UTF-8 string |
| `Unit` | the only value is `()`. It means "no value" |

- If integer arithmetic goes out of range, it is a `Panic` (no wrapping). Integer division by zero is also a `Panic`.
- An integer literal without a written type takes the type of the context. Without context it is `I64`, and a decimal is `F64`.
- Arbitrary-precision integers are not a language type. They are provided by the standard library as the `BigInt` type of `Zevic.BigInt` (see "Standard library, second and third batches").

### Composite types

- **`Array<T>`**: a growable array. A reference type (managed by the GC). When the elements are `struct`s or numbers, the elements are stored side by side.
- **`Map<K, V>`**: a hash table. Iteration is in insertion order. The key is a type that implements `Hashable` (in the first implementation only integers such as `I32`, `Char`, `Bool` and `String`).
- **`Option<T>`**: `Some(T)` or `None`. Used instead of `null`.
- **`Result<T, E>`**: `Ok(T)` or `Err(E)`. By default `Error` is used for `E`.
- **Tuples**: `(I32, String)`. Elements are taken out only by destructuring (`let (a, b): (I32, String) = t`).
- **Function types**: `fn(I32) -> I32`
- **Union types**: `I32 | String`. A nameless "one of several types" (see the section "Union types" below).
- **`Self`**: inside an `interface` and a type definition, it refers to the type itself.

`Option` and `Result` are `enum`s of the standard library (chapter "Type definitions").

### Writing types and inference

- The types of variables, parameters, fields and return values must always be written (only when the return value is `Unit`, `-> Unit` can be omitted).
- The type arguments of generics are decided by the type on the left-hand side or the types of the arguments (`let s: Stack<I32> = Stack.New()`). It is an error if they cannot be decided.
- Integer and decimal literals whose type is not decided become `I64` and `F64` after the other constraints are decided.
- The types of the parameters of a lambda are written. The return type is decided from the expression of the body.

### Type conversions

There are no implicit conversions. They are made explicit with methods named `ToXxx`.

| Conversion | Return value |
| --- | --- |
| Always fits (`I32` to `I64`, `I32` to `F64`, `U8` to `I32`) | a value |
| May not fit (`I64` to `I32`, `I32` to `U8`, `String` to `I32`) | `Result<T, Error>` |
| The version that cuts the range (such as `ToI32Wrap()`) | a value |
| `F64` to an integer (`ToI32()`, `ToI64()`, `Floor()`, `Ceil()`, `Round()`) | a value (the fractional part is cut off; `NaN` and out of range are a `Panic`) |
| `ToString()` of every type | `String` |

- When a conversion from `String` to a number fails, it returns an `Error` of `ErrorKind.InvalidFormat` (wrong format) or `ErrorKind.OutOfRange` (out of range).
- Arithmetic between integer types is only between the same types (`I32 + I64` is an error).
- Conversions to C types are in the chapter "C and C++ interop".

### Union types

`A | B | C` is a type that holds a value of exactly one of its members (a type for lightweight error handling in the style of Kotlin's `Result`, or for writing "a value or a failure" lightly). Unlike an `enum`, it is not declared, and the members are the types themselves.

```
fn Parse(s: String) -> I32 | ParseError {
    if (s == "1") { return 1 }          // a value of a member can be passed as it is
    ParseError.New("cannot parse ${s}")
}

let r: I32 | ParseError = Parse("x")
if (r is ParseError) {
    Console.Println(r.Msg)              // here r is a ParseError
} else {
    Console.Println("${r + 1}")         // here r is an I32
}
match (r) {
    n: I32 => Console.Println("ok ${n}"),
    e: ParseError => Console.Println(e.Msg),
}
```

- **The same type**: the order and the nesting of the members do not matter. `(A | B) | C` is the same type as `A | B | C`, and `B | A` as `A | B`. Writing the same type twice gives one. The name of the type lists the members in name order joined with `|` (error messages use this order too). It is an error if only one member is left. `Never` cannot be a member.
- **Implicit conversion** (the only implicit conversion in the language): the value of a member goes into a union type that contains that member. The value of a union type goes into a larger union type that contains all its members (`I32 | String` to `I32 | String | Bool`). The reverse (from a union to a member) is narrowed with `is` or `match`.
- A numeric literal takes the type of the integer (decimal) member if the expected union has exactly one. With two or more it becomes `I64` (`F64`), so it is an error if that is not a member.
- **`is` and `!is`**: `x is T` tells whether the value `x` of a union type is a `T` (`Bool`). It is an error if `T` is not a member. The precedence is the same as comparison (`<` and so on), and they cannot be chained.
- **Narrowing (smart casts)**: a local variable `x` that is not `mut` (including parameters) can be used as `T` (or as the union of the remaining members) within the range in which `x is T` is settled. The ranges are:
  - each branch of `if (x is T) { ... } else { ... }` (reversed for `!is`)
  - the right side of `&&` (`x is T && x.F`) and the right side of `||` (`x !is T || x.F`). Conditions joined with `!`, `&&` and `||` are also used as far as they are settled.
  - when the body of an `if` without `else` ends in `return`, `break` or `continue`, as in `if (x is T) { return ... }`, the rest of the block after it
  - `mut` variables, fields and expressions are not narrowed (because they can change in between). Take them into a `let` first.
- **`match`**: writing `name: Type` (or `_: Type`) as a pattern matches the member of that type and binds it to the name. Type patterns can be used only on values of union types. It is a compile error unless all members are covered (or `_` is used).
- **Branches of `if` and `match`**: when a union type is expected (the type of a `let`, the return type, a parameter), the value of each branch is converted to the union. Without an expectation, the types of the branches must be the same.
- Comparison (`==`) and embedding in `${}` cannot be done with the value of a union type (narrow it with `is` or `match` first).
- It can be used in generics as in `T | Error`. If the type argument cannot be decided from the other arguments or the return value, write it (`Pass<I32>(5)`).
- Implementation: held in the same form as an `enum` (a tag and an area as large as the largest member). A value type, which is copied.

### Equality and ordering

`==` is equality as a value, decided by the type.

| Type | Meaning of `==` |
| --- | --- |
| integers, `Bool`, `Char` | comparison of the values |
| `F32` `F64` | follows IEEE (`NaN == NaN` is false) |
| `String` | comparison of the content |
| `struct`, `enum`, tuples, `Option`, `Result` | automatic, field by field or variant by variant (when the content supports `==`) |
| `Array<T>`, `Map<K, V>` | element by element (when the elements support `==`) |
| `class` | by default comparison of references. If `Equatable` is implemented, `Equals` is called |

- `!=` is the negation of `==`. `==` between different types is an error.
- Whether two references are the same is checked with the prelude function `Same(a, b)`.
- `< > <= >=` can be used on integers, `Char`, `String` (byte order), `F32` and `F64`, and types that implement `Comparable`. Comparisons do not chain (`a < b < c` is an error).
- `struct` and `enum` have `Equatable` and `Hashable` automatically (when the content can have them). `Comparable` is written by hand.
- Integers, `Char`, `Bool` and `String` already implement `Equatable`, `Hashable` and `Comparable`. `F32` and `F64` have only `Equatable` and `Comparable` (`NaN` is ordered last), and are not `Hashable`.

## Variables, expressions and operators

Variables are declared with `let` (immutable) and `mut` (mutable), and the type and the initial value must always be written.

### Variables

```
let x: I32 = 10      // immutable
mut y: F64 = 2.5     // mutable
```

- The type and the initial value are required. There is no declaration without an initial value.
- A `let` variable cannot be reassigned, and **its content cannot be changed either**. `Push` and `Set` on an `Array` or a `Map`, calling a `mut fn` of a `class`, and assigning to a field are errors.
- A field of an element of a `mut` array can be assigned (`xs[i].Count += 1`). A `class` element is changed in place, and a `struct` element is taken out, changed and written back into the array. So for `struct` elements the array and the index are limited to simple expressions (a variable, a field, a number). For a `let` array it is an error (proposal 0004).
- To change something, declare it with `mut`.

```
mut words: Array<String> = ["a"]
words.Push("b")             // OK

let ws: Array<String> = ["a"]
ws.Push("b")                // error: the content of a let cannot be changed
```

- Function parameters are like `let` and cannot be changed. To change one, add `mut` (`fn Add(mut a: Array<I32>)`). Only a `mut` variable can be passed to a `mut` parameter.
- Value types such as `struct` are copied, so this rule matters for reference types (`class`, `Array`, `Map` and `StringBuilder`).
- At the top level of a module, only `let` (constants) can be written. `mut` cannot (global mutable state is forbidden).
- Declaring the same name twice in the same scope is an error. So is declaring a name that a variable of an outer scope of the same function already has (shadowing is not allowed): a `let`, a `for` variable, a pattern variable and the parameters of a lambda all count. Use another name. The one exception is a smart cast (`if (x is T)` makes `x` a `T` inside), which is the same variable. `_` can be used again and again.

### Blocks and expressions

- `{ ... }` is a block, and the last expression is its value. Without one it is `Unit`.
- `if` and `match` are expressions and can return values. All branches have the same type, and an `if` without `else` is `Unit`.
- Assignment is a statement, not an expression. `a = b = c` and `if (a = b)` cannot be written.
- `return`, `break`, `continue` and `Panic` can be written in the position of any expression (used as in `None => return`).

### Operator precedence

From the highest down.

| Rank | Operators | Associativity |
| --- | --- | --- |
| 1 | `.` (member), `( )` (call), `[ ]` (index), `?` | from the left |
| 2 | prefix `-` `!` `~` `await` | from the right |
| 3 | `*` `/` `%` | from the left |
| 4 | `+` `-` | from the left |
| 5 | `<<` `>>` `>>>` | from the left |
| 6 | `&` | from the left |
| 7 | `^` | from the left |
| 8 | bitwise or (one vertical bar) | from the left |
| 9 | `==` `!=` `<` `>` `<=` `>=` | none |
| 10 | `&&` | from the left |
| 11 | logical or (two vertical bars) | from the left |
| 12 | `..` `..=` | none |
| 13 | `=>` (lambda) | the body extends as far to the right as possible |

- Bit operations (`& | ^ ~ << >> >>>`) can be used only on integer types. Unlike C, they bind more strongly than comparison (`a & b == c` is `(a & b) == c`).
- Postfix operators (`.` `?` `[]`) are stronger than the prefix `-` and `!`. `-x.Abs()` is `-(x.Abs())`, and to call it on a negative number write `(-5).Abs()`.
- Comparisons and ranges do not chain. `a < b < c`, `a == b == c` and `1..2..3` are errors. `0..n - 1` is `0..(n - 1)`.
- `&&` and `||` short-circuit. `!` can be used only on a `Bool`.
- `+` is between numbers of the same type, or between `String`s.

### Integer and decimal arithmetic

- Going out of range with integers is a `Panic` (no wrapping). To wrap, use dedicated methods such as `WrapAdd(y)` (see the chapter "Standard library, first batch").
- Integer `/` truncates toward 0. The sign of `%` follows the left operand (as in C). Division by zero is a `Panic`.
- The shift amount can be of any integer type (a literal is an `I32`). A negative number or the width of the type or more is a `Panic`. `>>` shifts a signed integer arithmetically (the sign is kept) and an unsigned one logically; `>>>` always shifts logically, so `(-16_I32) >>> 28` is `15`. `>>>` is a shift only where it cannot close three lists of type arguments (`Array<Array<Array<I32>>>`).
- Decimals follow IEEE 754. `1.0 / 0.0` is infinity, not a `Panic`.
- There is no ternary operator, no `++` and no `--` (`if` is an expression, and `x += 1` is used).

### Assignment

```
x = 1
a[i] = 2
obj.Name = "x"
x += 1          // += -= *= /= %= &= |= ^= <<= >>= >>>= can be used
```

The left-hand side is a `mut` variable, a field of a `mut` variable, or an element of a `mut` array.

## Control flow

The control constructs are `if`, `while`, `loop`, `for` and `match`. The condition is always enclosed in parentheses, and the `{}` of the body cannot be omitted. `if` and `match` are expressions and can return values.

### if

```
if (x > 0) {
    Zevic.Console.Println("positive")
} else if (x == 0) {
    Zevic.Console.Println("zero")
} else {
    Zevic.Console.Println("negative")
}

let label: String = if (x > 0) { "positive" } else { "not positive" }
```
- The condition is only a `Bool` (`if (1)` is an error).
- Used as an expression, all branches have the same type and an `else` is needed. The type of an `if` without `else` is `Unit`.

### while and loop

```
while (i < 10) {
    i += 1
}

loop {
    if (done) { break }
}
```

- `loop` is an infinite loop, left with `break`. `break` carries no value.
- `break` and `continue` act on the innermost loop.
- A loop can be given a label with `name@`. `break@name` and `continue@name` act on the loop with that label (the same form as Kotlin).

```
outer@ for (row in rows) {
    for (x in row) {
        if (x < 0) { continue@outer }
        if (x == target) { break@outer }
    }
}
```

  - Only `while`, `loop` and `for` can carry a label. `name@` is written on the same line as the loop, with the `@` attached to the name.
  - In `break@name` there is no space between `break`, `@` and the name.
  - A label refers to a loop enclosing that position in the same function. A lambda cannot be crossed.
  - An unknown label, or a label with the same name as an enclosing loop, is an error.
  - When leaving, the `defer`s in between run from the inside out.

### for

```
for (i in 0..10) { ... }          // 0 to 9
for (i in 0..=10) { ... }         // 0 to 10
for (x in arr) { ... }
for (i, x in arr) { ... }         // for an array: (index, element)
for (k, v in map) { ... }         // for a Map: (key, value), in insertion order
for ((a, b) in pairs) { ... }     // when the elements are tuples
```

- There is no C-style `for (init; cond; step)`.
- The loop variable is like `let` and cannot be changed.
- The two-variable form is (index, element) for your own types too. Only `Map` is the exception, with (key, value). If the elements are tuples, destructure with the parenthesized `((a, b) in obj)`.
- The type of `0..n` follows the type of `n` (`I32` if `n: I32`). If both are constants, it is `I64`.
- `for (x in obj)` expands as follows (the rules for `Iterable` are in the chapter "Type definitions"):

```
mut it = obj.Iter()
loop {
    match (it.Next()) {
        Some(x) => { /* the body */ },
        None => break,
    }
}
```

### match

```
let kind: String = match (n) {
    0 => "zero",
    1..=9 => "one digit",
    10 | 20 | 30 => "a round number",
    n if (n > 100) => "large",
    _ => "anything else",
}
```

- It is a compile error if it is not exhaustive. `_` can gather the rest. A warning is given for patterns that cannot be reached.
- The values of the branches all have the same type.
- What can be written as a **pattern**:
  - literals (`0`, `"a"`, `'x'`, `true`) and ranges (`1..=9`)
  - `_` (anything) and a binding to a variable (`n`)
  - tuples (`(a, b)`)
  - variants of an `enum` (`Shape.Circle(r)` with positional arguments, `Shape.Named { Size: s, .. }` with names; `..` ignores the rest)
  - nesting (`Ok(Some(v))`)
  - several alternatives joined with `|` (`0 | 1`)
  - a member of a union type (`n: I32`, `_: Error`; see the section "Union types")
  - guards (`n if (n > 100)`). The condition of a guard is also enclosed in parentheses.
- An alias for the whole (`all @ Shape.Circle(_)`) is a future consideration.
- The only variants that can be written without qualification are `Some`, `None`, `Ok` and `Err`. Your own `enum`s are qualified with the type name, as in `Shape.Circle`.

### return, break, continue and Panic

```
let line: String = match (Zevic.Console.Prompt("Age: ")) {
    Some(l) => l,
    None => return,
}
```

- `return`, `break`, `continue` and `Panic` can be written in the position of any expression (the type `Never` is not visible to users).
- `return` leaves the function. In a function that returns `Unit`, write a `return` without a value.
- The last expression of a function body is the return value (`return` can be omitted).

### defer

```
fn Load(path: String) -> Result<String, Error> {
    let f: Zevic.Fs.File = Zevic.Fs.Open(path, "r").Context("opening ${path}")?
    defer f.Close()
    f.ReadAll()
}
```

- `defer statement` or `defer { ... }` runs the code when the enclosing block is left (per block, not per function).
- When there are several, they run in order starting from the one written last.
- It runs on a normal end, `return`, `break`, `continue` and an early return by `?`. It does not run on a `Panic` or `Zevic.Env.Exit`.
- The expression of the return value is evaluated first, and then the `defer`s run (in the example above, `Close()` runs after the result of `ReadAll()` is decided).
- Variables inside a `defer` see the value at the time it runs (the arguments are not fixed at the time of the `defer`).
- `return`, `break`, `continue` and `?` cannot be written inside a `defer`. The result of a call that returns a `Result` is discarded.
- Implementation: at each exit of a block, the compiler copies the deferred code into the IR.

### Asynchronous code (async, await)

```
import Zevic.Async

let a: Async.Task<I64> = async { slow(3) }     // starts running at once on another thread
let b: Async.Task<I64> = async { slow(4) }
let total: I64 = await a + await b              // wait for the end and take out the result
```

- `async { ... }` is an expression of type `Async.Task<T>` (`T` is the type of the value of the block). It is the same as `Async.Spawn(() => { ... })`.
- `await e` is a prefix operator, as strong as `!`. It is the same as `e.Await()`. A `Task` can be awaited any number of times, and the same value is returned.
- Functions do not get `async`. An asynchronous function is an ordinary function that returns a `Task<T>`.
- `return`, `break` and `?` inside the block only leave the block, as in a lambda.
- Memory is shared between threads. To pass things safely, use `Async.Channel<T>` (`Send`, `Recv`, `Close`) and `Async.Mutex` (`Lock`, `Unlock`).
- Using a `mut` local variable of the enclosing function inside an `async` block is an error (because it would race). Class values, however, can be shared as references.
- A `Panic` inside a `Task` stops the whole program. When `main` ends, the program ends without waiting for running tasks.

### Random numbers (Zevic.Random)

```
import Zevic.Random

mut rng: Random.Rng = Random.Rng.New(42)       // the same seed gives the same sequence on every system
let dice: I64 = rng.Int(1, 7)                    // 1 or more, less than 7
let p: F64 = rng.Float()                         // 0.0 or more, less than 1.0
Random.Shuffle(rng, xs)                          // reorder
let one: Option<I64> = Random.Pick(rng, xs)      // pick one (None when empty)
```

- A generator without a fixed seed is `Random.Rng.Seeded()` (made from the clock). The methods are `NextU64`, `Int(low, high)`, `Float` and `Bool`.
- The algorithm is SplitMix64. **It cannot be used for cryptography.** Do not share a generator between threads; make one per task. See `docs/proposals/0005-random.md` for details.

### JSON (Zevic.Json)

```
import Zevic.Json

let v: Json.Value = Json.Parse("{\"name\": \"zevic\", \"tags\": [1, 2]}")?
let name: String = v.Get("name").UnwrapOr(Json.Value.Null).AsString().UnwrapOr("?")
Console.Println(Json.Stringify(v))      // {"name":"zevic","tags":[1,2]}
Console.Println(Json.Pretty(v))         // indented
```

- `Json.Value` is an enumeration of `Null`, `Bool(Bool)`, `Number(F64)`, `Str(String)`, `List(Array<Value>)` and `Object(Map<String, Value>)`. Values are taken out with `AsBool`, `AsF64`, `AsI64`, `AsString`, `AsArray` and `AsObject` (`None` when the kind is different), `Get(key)` and `At(index)`.
- The error of `Parse` is `ErrorKind.Parse` and includes the line and column. It follows RFC 8259 strictly (a trailing comma or comments are errors). Nesting is limited to 512 levels.
- Objects keep the order of their keys. Numbers are `F64` (integers up to 2^53 are exact). See `docs/proposals/0006-json.md` for details.

### HTTP

The standard library has no HTTP since 0.6.0 (it was `Zevic.Http` in 0.5.x). TCP and UDP are in `Zevic.Net`, and HTTP is in two packages, so that the standard library stays small:

- the client (HTTP and HTTPS, redirects, compressed answers, proxies, timeouts) is the package [`zevic-lang/curl`](https://github.com/zevic-lang/curl), on top of libcurl;
- the server is the package [`zevic-lang/httpd`](https://github.com/zevic-lang/httpd), on top of `Zevic.Net`.

See `docs/proposals/0003-http.md` for what `Zevic.Http` was and why it moved.

## Functions and lambdas

Functions are declared with `fn`, and the types of the parameters and the return value must always be written. There is only one function of a given name in a module (no overloading).

### Declaring functions

```
fn Add(a: I32, b: I32) -> I32 {
    a + b
}

fn Greet(name: String) {                 // only when the return value is Unit, -> Unit can be omitted
    Zevic.Console.Println("Hello, ${name}")
}

fn Main() -> Unit { ... }                // it may be written too
fn Main() -> Result<Unit, Error> { ... } // an error ends the program with exit code 1
```

- The last expression of the body is the return value. To leave in the middle, write `return value` (just `return` for `Unit`).
- Parameters cannot be changed. To change one, add `mut` (`fn Fill(mut a: Array<I32>)`).
- There is no syntax for declaring a function inside a function (use a lambda).
- Recursion can be used. The order of declarations does not matter, and a function can be called from anywhere in the module.

### Variadic arguments (params)

Only the last parameter can be a `params`. The caller writes the values in a row, and the receiving side gets them as an array.

```
fn Sum(params nums: Array<I32>) -> I32 {
    nums.Reduce(0, (acc: I32, x: I32) => acc + x)
}

Sum(1, 2, 3)          // nums is [1, 2, 3]
Sum()                 // nums is []
```

`params` is a contextual keyword and has a meaning only at the start of a parameter declaration.

### Overloading, default arguments and named arguments

None of the three exists. Use the following instead.

- You want several ways to create something: provide static functions with different names (`Point.Origin()`, `Point.FromPolar(r, theta)`)
- You want the same function for each numeric type: make it a method of the type (`x.Abs()`, `a.Min(b)`)
- You want to omit an argument: use a function with another name, or `params` or `Option`

### Using functions as values

A function is a value, and can be put in a variable or passed as an argument. The type is `fn(parameter types) -> return type`.

```
fn Show(x: I32) -> Unit { Zevic.Console.Println("${x}") }

let f: fn(I32) -> Unit = Show
nums.Each(Show)
```

### Lambdas and closures

```
let inc: fn(I32) -> I32 = (x: I32) => x + 1

nums.Each((x: I32) => Zevic.Console.Println("${x}"))

nums.Each((x: I32) => {              // several lines are written with {}; the last expression is the value
    let y: I32 = x * 2
    Zevic.Console.Println("${y}")
})
```

- The types of the parameters are written. The return type is decided from the expression of the body.
- `return`, `break` and `?` inside a lambda only leave the lambda, not the enclosing function. To leave the enclosing function in the middle, use `for`.
- `mut` variables of the enclosing function can be captured, and changes are visible outside (they are shared). Captured variables are managed by the GC.
- The body extends to the right of `=>` as far as possible.

### Generic functions

```
fn First<T>(a: Array<T>) -> Option<T> {
    a.Get(0)
}

fn Max<T: Comparable>(a: T, b: T) -> T {
    if (a.Compare(b) >= 0) { a } else { b }
}
```

- Type arguments are decided from the types of the arguments or the type on the left-hand side. They may also be given explicitly, as in `First<I32>(a)`.
- Constraints on type arguments are written `<T: Hashable>`. There is no `where`. Constraints come in implementation stage 5 (together with `interface`); until then only the built-in types are covered.
- Implementation: a separate function is made for each type used (monomorphization).

### Names of functions

- Public functions are `UpperCamelCase`, private ones `lowerCamelCase`.
- Functions of other modules are called qualified with the imported path (or alias) (`Zevic.Console.Println`, `U.Add`).

## Type definitions

Your own types are defined with `struct` (a value type), `class` (a reference type) and `enum` (choices with data), and common promises are expressed with `interface`. There is no inheritance; code is shared with the default implementations of `interface` and with composition through fields.

### class and struct

```
class Person {
    let name: String              // lower case = private (inside the module)
    mut Age: I32                  // upper case = public
    mut Tags: Array<String> = []  // an initial value of a field

    fn Init(name: String, age: I32) {
        this.name = name
        this.Age = age
    }

    fn Name() -> String { this.name }
    mut fn Birthday() { this.Age += 1 }
    static fn Anonymous() -> Person { Person.New("?", 0) }
}

mut p: Person = Person.New("Taro", 20)
p.Birthday()
```

|  | `class` | `struct` |
| --- | --- | --- |
| Kind | reference type (managed by the GC) | value type (copied on assignment) |
| Creation | `Type.New(...)` | `Type.New(...)` |
| Implementing an `interface` | possible | possible (a value made into an `interface` type is placed on the heap) |
| Default of `==` | comparison of references | field-by-field comparison |

**Rules**

- A field is written `let name: Type` or `mut name: Type`, and an initial value can be given with `= expression`. A capital first letter is public, a small one is private (visible only inside the same module).
  - **`mut`** fields can be changed (from a `mut` variable, or inside a `mut fn`), as before.
  - **`let`** fields can be set only inside `Init` (through `this`) and cannot be changed after that, not even by a `mut` variable. A `let` field also cannot be changed in place (`items.Push(x)` on a `let` field is an error), the same as a `let` variable.
  - A `static` field is a constant: `static let Name: Type = value` (`static mut` is an error).
  - Only `class` and `struct` have fields written like this. The fields of an `extern struct` stay `Name: Type`.
  - The old form without `let` or `mut` (`name: Type`) is an error (before 2026-11-24 it was the only way to write a field). Write `mut name: Type`, which means the same.
- Methods are `fn`. **`this` cannot be omitted** (`this.name`).
- **`mut fn`** can change the fields of `this`. It can be called only from a `mut` variable. Inside an ordinary `fn`, the content of `this` cannot be changed (deep immutability).
- **`static fn`** and **`static` fields** are called with the type name, as in `Person.Anonymous()`. A `static` field is a constant and cannot be assigned (mutable global state cannot be held).
- To assign to a public field from outside the class, the variable must be `mut`.
- There is no inheritance. To use the features of another type, hold that type in a field and write forwarding methods for what you need.

```
class Labeled {
    mut Inner: Circle
    mut Label: String

    fn Init(inner: Circle, label: String) {
        this.Inner = inner
        this.Label = label
    }
    fn Area() -> F64 { this.Inner.Area() }     // forwarding is written by hand
}
```

### Creation (Init and New)

- The constructor is `Init`. Creation is `Type.New(...)`, a static function made by the compiler.
- `New` allocates the area, puts in the initial values of the fields, calls `Init(...)` and returns the reference (or the value). `New` always succeeds.
- `Init` cannot be called directly (`p.Init(...)` is an error). It has no return value. `Init` is implicitly a `mut fn`.
- By the time `Init` is left, all fields must be initialized (fields with an initial value may be omitted).
- A class without an `Init` also gets a `New`. Then **all fields need an initial value**.
- There is only one `Init` (no overloading). Several ways of creating are made as static functions (`Point.Origin()`).
- Creation that can fail (opening a file, parsing) is not a `New` but a static function that returns a `Result`.
- `struct` has `New` too: `let p: Point = Point.New(1, 2)`.
- `extern struct`, which should have the same layout as a C struct, is in the chapter "C and C++ interop".

### enum

```
enum Shape {
    Circle(F64),
    Rect(F64, F64),
    Named { Name: String, Size: F64 },
    Empty,

    fn Area() -> F64 {
        match (this) {
            Shape.Circle(r) => 3.14 * r * r,
            Shape.Rect(w, h) => w * h,
            Shape.Named { Size: s, .. } => s * s,
            Shape.Empty => 0.0,
        }
    }
}

let s: Shape = Shape.Circle(2.0)
```

- There are three kinds of variants: without data (`Empty`), with positional arguments (`Circle(F64)`) and with names (`Named { ... }`).
- The value of a named variant is made in the same form as the pattern: `Shape.Named { Name: "x", Size: 3.0 }` (all fields are needed, in any order; the expressions are evaluated in the order of the declaration). Making a positional variant with `{ }`, or a named variant with `( )`, is an error (added on 2026-10-31).
- A value type. `==` and `Hashable` are added automatically when the content supports them.
- Variants are qualified with the type name, as in `Shape.Circle`. Only `Some`, `None`, `Ok` and `Err` can be written without qualification.
- Methods and implementations of `interface`s can be written. There is no inheritance.
- When an `enum` holds itself (recursion), it holds it through a `class` or an `Array` field.
- `Option` and `Result` are defined by the standard library with this mechanism.

```
enum Option<T> { Some(T), None }
enum Result<T, E> { Ok(T), Err(E) }
```

### interface

```
interface Shape {
    fn Area() -> F64
    fn Describe() -> String {            // a default implementation
        "area = ${this.Area()}"
    }
}

class Circle : Shape {
    mut r: F64
    fn Init(r: F64) { this.r = r }
    fn Area() -> F64 { 3.14 * this.r * this.r }
}

let s: Shape = Circle.New(2.0)
```

- The `interface`s to implement are listed after `:` separated by commas, as in `class Dog : Hashable, Printable` (the same for `struct`).
- An `interface` can have default implementations. If the defaults of two `interface`s collide, it is an error to be fixed by rewriting it in the type.
- An `interface` can extend another `interface` (`interface Hashable : Equatable`). It only adds requirements and holds no state.
- A value of an `interface` type is held as a pair (a reference to the object, a function table), and calls are resolved dynamically.
- An `interface` that uses `Self` (`Equals(other: Self)`) is **only for generic constraints** and cannot be used as the type of a value.
- The return value of an implementing method may be a more concrete type than in the `interface` declaration (for example `Iter()` returns a concrete `ListIter<T>`).
- Generic methods cannot be put in the function table of an `interface`. They can be written as default implementations (made for each type used).

### Standard interfaces

```
interface Equatable { fn Equals(other: Self) -> Bool }
interface Hashable : Equatable { fn Hash() -> U64 }
interface Comparable : Equatable { fn Compare(other: Self) -> I32 }   // negative / 0 / positive

interface Iterator<T> { mut fn Next() -> Option<T> }
interface Iterable<T> {
    fn Iter() -> Iterator<T>
    // the following are default implementations (writing only Iter() is enough to use them)
    fn ToArray() -> Array<T>
    fn Each(f: fn(T) -> Unit)
    fn EachIndexed(f: fn(I64, T) -> Unit)
    fn Map<U>(f: fn(T) -> U) -> Array<U>
    fn Filter(f: fn(T) -> Bool) -> Array<T>
    fn Reduce<U>(init: U, f: fn(U, T) -> U) -> U
    fn Find(f: fn(T) -> Bool) -> Option<T>
    fn Any(f: fn(T) -> Bool) -> Bool
    fn All(f: fn(T) -> Bool) -> Bool
    fn Count(f: fn(T) -> Bool) -> I64
}
```

- `Map` and `Filter` return arrays (they are not lazy).
- `Array`, `Map` and ranges (`0..n`) already implement `Iterable`.
- Every type has `ToString()`. For primitives it is built in; for `struct`, `enum` and `class` a default is made that prints the type name and the fields. If you write `fn ToString() -> String` yourself, that one is used (`"${x}"` calls `x.ToString()`).

### Generics

```
class Stack<T> {
    mut items: Array<T> = []
    mut fn Push(x: T) { this.items.Push(x) }
    mut fn Pop() -> Option<T> { this.items.Pop() }
}

class Cache<K: Hashable, V> { ... }
fn Largest<T: Comparable + Hashable>(a: Array<T>) -> Option<T> { ... }
```

- `struct`, `class`, `enum`, `interface` and functions can take type parameters.
- Constraints are written `<K: Hashable>`, and several are joined with `+`. There is no `where`.
- Separate code is made for each type argument used (monomorphization).
- Constraints come in implementation stage 5 (together with `interface`). Until then the keys of a `Map` are only built-in types.

### Destruction

Destructors and finalizers are not shown to users. Cleanup of things like files is done with `defer`.

## Modules and import

Code is divided into **modules**. A file always begins with exactly one `module` declaration (it cannot be omitted).

```
module Main

import Zevic.Console
import MyApp.Util.Math as M

fn Main(args: Array<String>) {
    Console.Println("sum = ${M.Add(1, 2)}")        // it can also be written Zevic.Console.Println
}
```

### module

- The name is PascalCase separated by `.` (`MyApp.Util.Math`). The first part starts with a capital letter. A later part may start with a lowercase letter (`MyApp.Server.internal`); such a module is private and can be imported only from its parent module and the modules below it. zevdoc does not document it.
- Several files that declare a `module` of the same name form one module.
- The module name matches the directory structure in the package (`src/Util/Math.zev` is `MyApp.Util.Math`). Only the `src/Main.zev` of an executable is `module Main`.
- The standard library starts with `Zevic.` (`Zevic.Console`, `Zevic.Fs`). `Zevic` is reserved and cannot be used for the name of a user's package.

### import

- `import` is written with the full path. There is no wildcard (`import X.*`) and no way to import only some of the names.
- Without `as`, the full path is also used when using the module (`MyApp.Util.Math.Add(1, 2)`).
- **The standard library can omit the leading `Zevic`**. After `import Zevic.Console`, both `Console.Println("hi")` and `Zevic.Console.Println("hi")` can be written (they are the same). If the omitted name collides with another `import` or one of your own names, it is an error, so use the full path or `as`.
- To write it shorter, use `as` (`import Zevic.Console as C` gives `C.Println("hi")`).
- With `as`, the original name can no longer be used (only `C.Println`).
- A collision of aliases is an error. Importing the same module twice is also an error.
- Put the `import`s together at the top of the file, directly after `module`.
- **Circular `import`s are forbidden.** The dependencies must go in one direction (the compiler shows the path of the cycle).

### Visibility

| Start of the name | Where it is visible |
| --- | --- |
| upper case | public (can be used from other modules) |
| lower case | private (can be used only from files of the same module) |

- It applies to all of functions, types, fields, methods and `static` fields.
- Even when a type is public, its lower-case fields are not visible from outside.
- There are no keywords such as `private`.
- **Modules too.** A module name whose segment (after the first) starts with a lower-case letter is private to its parent: `Server.internal` can be imported only by `Server` and the modules below it (`Server.Net`, `Server.internal.x`). From anywhere else, `import Server.internal` is an error. This is like `internal` in Go; use it for the parts of a package that other packages must not depend on.

### The prelude

The only names that can be used without `import` are the following.

- Types: `I8` `I16` `I32` `I64` `U8` `U16` `U32` `U64` `F32` `F64` `Bool` `Char` `String` `Unit` `Array` `Map` `Option` `Result` `Error`
- Variants: `Some` `None` `Ok` `Err`
- Built-ins: `Panic` `Assert`
- Standard `interface`s: `Equatable` `Hashable` `Comparable` `Iterable` `Iterator`

Anything else (`Console`, `Math`, `Fs` and so on) needs an `import`.

### The entry point

- An executable (`kind = "bin"`) starts at the public function `Main` of `module Main`. There must be **exactly one**.
- The parameters are none or `args: Array<String>`. The result is nothing (`Unit`) or `Result<Unit, Error>`: the four forms are all that are allowed.
- `args` are the command-line arguments. The program name is not included (`args[0]` is the first argument).
- The exit code is returned with `Env.Exit(code)` (needs `import Zevic.Env`). If `Main` returns a `Result<Unit, Error>` and it is an `Err`, the program writes `error: ` and the message to the standard error and ends with exit code 1, so `?` can be used in `Main`. A `Result` of another type is an error.
- A library (`kind = "lib"`) has no `module Main`.

### Search rules

1. The directory that has `zevic.toml` is the root of the package.
2. The modules of your own package are found from the directory structure under `src/`.
3. Dependency packages (fetched with `zevpm get`) are found by the names in `[deps]` of `zevic.toml`. The package name of the dependency becomes the first part of the module name.
4. The standard library is the `Zevic` package bundled with the compiler (`stdlib/`: `stdlib/zevic.toml`, and the module `Zevic.Name` in `stdlib/Zevic/Name/Name.zev`). The check of `zevic = ">=..."` is done against the version of this package.

```
myapp/
  zevic.toml
  src/
    Main.zev          // module Main
    Util/Math.zev     // module MyApp.Util.Math
```

## Error handling and Panic

Errors are divided into two kinds. **Failures that can happen** are returned as a `Result`, and **bugs in the program** stop it with a `Panic`. There are no exceptions.

| Kind | Examples | Handling |
| --- | --- | --- |
| Failures that can happen | a missing file, a string that is not a number, a lost connection | return `Result<T, Error>` |
| Bugs | an array index out of range, a failed `Unwrap`, integer overflow, division by zero | `Panic` (stops the program) |

### Result and ?

```
import Zevic.Fs

fn ReadPort(path: String) -> Result<U16, Error> {
    let text: String = Fs.ReadAll(path)?           // on Err, return from the function on the spot
    let n: I32 = text.Trim().ToI32()?
    if (n < 0 || n > 65535) {
        return Err(Error.New(ErrorKind.Invalid, "port out of range: ${n}"))
    }
    Ok(n.ToU16())
}
```

- `expression?` takes out `x` for `Ok(x)`, and for `Err(e)` does a `return` from the function with that `e`.
- `?` can be used only inside a function whose return value is `Result<_, Error>`. The error type is fixed to `Error`, so no conversion is needed.
- `?` cannot be used on an `Option` either. Turn it into a `Result` with `OkOr` first.
- When it succeeds with no value, return `Ok(())`.
- A `Result` cannot be ignored. A call whose return value is not used gives a warning (to discard it explicitly, use `let _: ... =`).

### Error

```
class Error {
    mut Kind: ErrorKind
    mut Message: String
    mut Cause: Option<Error>
}

enum ErrorKind { NotFound, Invalid, InvalidFormat, OutOfRange, Permission, Io, Parse, Timeout, Other }
```

| Method | Meaning |
| --- | --- |
| `Error.New(kind, message)` | create |
| `e.Kind()` / `e.Message()` / `e.Cause()` | read |
| `r.Context(msg)` | on `Err`, wrap it in a new `Error` and keep the original as the `Cause` |
| `r.MapErr(f)` | convert the content of the `Err` |
| `o.OkOr(e)` | turn an `Option` into a `Result` (`Err(e)` for `None`) |
| `r.Unwrap()` / `r.UnwrapOr(d)` | Panic on `Err` / a default value |
- `ErrorKind` is only a classification; detailed information goes in the message.
- What each kind means, for the standard library and for programs that follow it: `NotFound` (a file, a key or a name is not there), `Invalid` (the value of an argument is not acceptable: empty, not allowed), `InvalidFormat` (the text or data could be read, but its structure or content is not what was expected: a schema violation, a missing required item), `OutOfRange` (a number does not fit the type or the range), `Permission`, `Io` (the system failed to read or write), `Parse` (the text cannot be read: wrong syntax or number format), `Timeout`, `Other`.
- `ErrorKind` is an **open** enum: a minor release may add a kind. So a `match` on an `ErrorKind` must have a `_` arm (or a name) for the other kinds, and the compiler says so if it does not. The other enums of the standard library are closed.
- Your own types cannot be put in an `Error`. When the classification is not enough, use `Other` and tell them apart by the message.
- `ToString()` prints `kind: message`, followed by `caused by: ...` if there is a cause.

### Panic

```
Panic("unreachable state")        // can be written in the position of an expression of any type
Assert(x > 0, "x must be positive")
```

- `Panic(msg)` writes the message, the file name and the line number to standard error and exits with **exit code 101**. It cannot be recovered from.
- The return type is `Never` (as an expression it can be any type).
- `Assert(cond, msg)` does a `Panic` when `cond` is `false`. It does not disappear in release builds.
- Built-in operations that cause a Panic:
  - `a[i]` out of range, and a missing key in `m[k]`
  - `Unwrap()` hitting `None` / `Err`
  - integer arithmetic overflowing, division or remainder by `0`, a shift amount of the width or more
  - those `ToXxx()` that do not return a `Result` when out of range (see the conversion table in the chapter on types)
- For operations that should wrap around, use `WrapAdd`, `WrapSub` and `WrapMul`.
- `defer` is **not run** before a Panic (the program stops at once). Write code that needs cleanup on the assumption that the OS cleans up.
- A Panic inside an `export "C"` function called from the C side also ends the process as it is (it does not return to the C side).

### Exit codes

| Exit code | Meaning |
| --- | --- |
| 0 | `Main` returned normally (or `Ok(())`) |
| 1 | `Main` returned an `Err` |
| 101 | `Panic` |
| any | `Env.Exit(code)` |

### Relation to tests

A `Panic` inside a `test` block makes that test fail and moves on to the next test (see the chapter on tests).

## Memory management

Zevic manages memory with a GC (garbage collector). Users do not write deallocation. Low-level control of memory is not a goal of this language.

### Policy

- The implementation uses the vendored **Boehm GC**. It is a conservative GC, so the compiler does not have to make stack maps.
- By default (Linux, Windows, macOS) the collector is our own (`runtime/gc_own.c`): also conservative, non-moving mark and sweep, with the threads stopped for the collection (proposal 0018). `zevicc --gc boehm` (or `ZEVIC_GC=boehm`) links the vendored Boehm GC instead; the other targets use that.
- `class`, `Array`, `Map`, `String` and the environments of closures are all placed on the GC heap. `struct` and `enum` are values, placed inside their owner (a variable, a field, an element of an array).
- Allocation is concentrated in runtime functions. The code the compiler generates allocates in no other way.

| Function | Use |
| --- | --- |
| `zevic_alloc(size)` | an area that may contain pointers (`class`, `Array<class>` and so on) |
| `zevic_alloc_atomic(size)` | an area that contains no pointers (the content of a `String`, `Array<I32>` and so on). The GC does not examine the content. |

- There is no way to call deallocation. There is no `Drop` or `Dispose` either.
- **OS resources** such as files and sockets are closed with `defer` (do not rely on the timing of GC collection).

```
import Zevic.Fs

let f: Fs.File = Fs.Open(path)?
defer f.Close()
```

### Stages of implementation

1. The first compiler (`zevic0`) runs without a GC. `zevic_alloc` just calls `malloc` and never frees.
2. Once it works, the content of `zevic_alloc` is replaced with the Boehm GC. The callers do not change.
3. The initialization of the runtime (`GC_init`) is called at the start of the `main` the compiler makes.

### Threads and the GC

- Threads (`Zevic.Thread` and `Zevic.Async`) use the thread-aware build of the Boehm GC. Threads are created through a wrapper of the runtime.
- The state of the runtime (error numbers, the working values for starting processes, the target of the test `longjmp`) is kept per thread.

### Settings

- Tuning of the GC (the upper limit of the heap, the frequency of collection) is done with environment variables (`ZEVIC_GC_...`). It cannot be touched from source code.
- `unsafe` blocks give manual memory next to the GC (next section). A `NoGC` mode is not in the specification for now (see "Open questions and future considerations").

### Manual memory (`unsafe`)

`unsafe { ... }` is a block (it has a value, like any block). Only inside it can memory be managed by hand. `unsafe` is a keyword; a lambda written inside an `unsafe` block is **not** unsafe itself.

```
import Zevic.Unsafe

unsafe {
    let p: *I64 = Unsafe.Alloc<I64>(4)   // room for 4 values, zero-filled
    p.Write(0, 10)
    p.Offset(1).Write(0, 20)
    let a: I64 = p.Read(0)
    Unsafe.Free(p)
}
```

| Name | Meaning |
| --- | --- |
| `Unsafe.Alloc<T>(n: I64) -> *T` | memory for `n` values of `T`, filled with zeros; a null pointer when there is no memory |
| `Unsafe.Free(p: *T)` | gives it back; only for what `Alloc` returned (`Free` of a null pointer does nothing) |
| `Unsafe.Cast<U>(p) -> *U` | the same address as another type |
| `p.Read(i) -> T`, `p.Write(i, v)` | the `i`-th value (counted in values, not bytes); `*p` is `p.Read(0)` and `*p = v` is `p.Write(0, v)` |
| `p.Offset(n) -> *T` | the pointer `n` values further |
| `p.IsNull() -> Bool` | allowed outside `unsafe` |
| `Unsafe.At<T>(address: U64) -> *T` | the pointer at a fixed address (memory-mapped registers, a frame buffer); `unsafe` only |
| `p.Address() -> U64` | the address as a number; allowed outside `unsafe` |
| `p.ReadVolatile(i) -> T`, `p.WriteVolatile(i, v)` | like `Read` and `Write`, but the compiler must not remove, merge or reorder them (device registers); numbers, `Bool`, `Char` and pointers only |

- The pointer is the same `*T` as in the C interop. `Read`, `Write` and `Offset` work on a pointer that came from C too.
- **No range check, no check of use after `Free`, no check of a second `Free`.** These are the programmer's.
- `T` must be something the GC has nothing to do with: a number, `Bool`, `Char`, a pointer, or a struct, tuple or enum made only of those. A `String`, a class, an `Array`, a function and so on are a compile error (the GC does not scan this memory, so such a reference would be lost). The same check applies to `Read` and `Write`.
- `T` cannot be `Unit` or `CVoid` (no size); use `Unsafe.Cast` to get a pointer to a sized type.
- Calling `extern "C"` functions does not need `unsafe` (as before).
- Using any of these outside `unsafe` is a compile error.

#### Variables and atomic operations

For code that must keep state for the whole program (a collector, a kernel), and may be called from several threads (proposal 0020):

| Name | Meaning |
| --- | --- |
| `Unsafe.Slot<T>("name") -> *T` | the one zero-filled variable of the program with that name; the same name is the same variable (with the same size) |
| `Unsafe.TlsSlot<T>("name") -> *T` | the same, one for each thread |
| `p.AtomicLoad(i) -> T`, `p.AtomicStore(i, v)` | an atomic read and write |
| `p.AtomicXchg(i, v) -> T` | stores `v`, gives the old value |
| `p.AtomicAdd(i, v) -> T` | adds `v`, gives the old value (also `AtomicSub`, `AtomicAnd`, `AtomicOr`, `AtomicXor`) |
| `p.AtomicCas(i, expected, v) -> Bool` | stores `v` if the value is `expected`; true if it did |
| `Unsafe.Fence()` | a full memory barrier |

- `name` is a string literal. All the operations are sequentially consistent.
- `T` of an atomic operation is an integer of 1, 2, 4 or 8 bytes, or a pointer (a pointer can be loaded, stored, exchanged and compared, not added to).

#### `unsafe fn`

A function can be declared `unsafe`: its whole body counts as `unsafe`, and it can only be called from an `unsafe { ... }` block or from another `unsafe fn`.

```
unsafe fn Total(p: *I64, n: I64) -> I64 { ... }

let t: I64 = unsafe { Total(p, 3) }
```

- It works on top-level functions and on methods (`unsafe fn`, `static unsafe fn`, `mut unsafe fn`; the keywords can come in any order before `fn`).
- Calling it anywhere else is a compile error, also inside a lambda written in an `unsafe` block (a lambda is not unsafe).
- An `unsafe fn` cannot be used as a value (`let f = Danger`), because the call would then be unchecked.
- A method of an `interface` cannot be `unsafe`, and a method that is `unsafe` does not satisfy an interface method: a value of the interface could be called outside `unsafe`.

### Inline assembly (`Unsafe.Asm`)

`Unsafe.Asm<T>(code, constraints, args...)` puts machine instructions into a function (proposal 0019). It is for what no other construct can do: `cli`, `hlt`, `in` and `out`, reading a control register, a system call. It can only be used inside `unsafe`.

```
unsafe {
    Unsafe.Asm<Unit>("cli", "")                                   // no result
    let cr3: U64 = Unsafe.Asm<U64>("mov $0, cr3", "=r")           // a result
    let v: U8 = Unsafe.Asm<U8>("in al, dx", "={al},{dx}", port)   // an operand, and a result in a fixed register
}
```

- `T` is `Unit`, a number or a pointer. `code` and `constraints` are string literals (no `${...}`). The operands are numbers or pointers.
- The code and the constraints are those of LLVM: the operands are written `$0`, `$1`, … (outputs first, then the arguments in order), a `$` itself is `$$`, and several instructions are separated by a newline (`\n`) or `;`. The constraints are a list separated by commas: `=r` is an output in any register, `r` an input, `{rax}` a named register, `0` the same register as operand 0, `i` a constant, `m` memory, `~{rcx}` a register the code changes. (This is the language of `llvm::InlineAsm`; the LLVM reference calls it "Inline Assembler Expressions".)
- On x86 the code is written in **Intel syntax**; on every other processor the syntax of that processor's assembler. The code is for one processor: use `--target`, and keep a function per architecture (a kernel has one anyway).
- The compiler always adds the memory and (on x86) the flags and the direction flag to the registers that the code may change, and the code is never removed or moved (`sideeffect`). So there is no need to write them, and `Unsafe.Asm` is also a compiler barrier.
- A label must be different in every place where the function is inlined: write it with the unique number of the call, `L${:uid}:` and `jnz L${:uid}` (in a Zevic string the `$` of `${` is written `\${`). The numeric labels `1:`/`1b` work only in the AT&T syntax, so not on x86.
- A mistake in the code (a wrong instruction, a wrong constraint) is found by LLVM when the object is written, and the error comes from the assembler, not from Zevic.
- It does not work in a program for WebAssembly.

### Freestanding programs (no OS)

`zevicc --freestanding` compiles a program that does not use the runtime or the garbage collector, so that it can run without an operating system (a kernel, firmware, a boot loader).

```
zevic --freestanding --target riscv64-unknown-elf -T linker.ld --entry _start kernel.zev boot.S -o kernel.elf
```

- The runtime (`zevic_rt`) and the GC are not linked, no C library is linked, and `-ffreestanding -nostdlib -static` is used. Nothing starts `Main`: the entry point is yours (`--entry`, an assembly file, or a function written with `export "C"`).
- `-T`/`--linker-script` gives the linker script, `--entry` the entry symbol. `--cflag` and `--ldflag` pass a flag to the C compiler or the linker. `.c`, `.s` and `.S` files can be given as inputs. With `-o name.o` (or `.obj`) only an object file is made, to be linked by your own build.
- It is an error to use anything that needs the runtime: `String`, `Array`, `Map`, closures, `class` objects, interfaces, threads, tasks and the standard library modules that depend on them. `struct`, numbers, `Bool`, `Char`, tuples, enums, pointers, `unsafe`, `Zevic.Unsafe` and `extern "C"` work. The error names the function and what it needs.
- **A panic handler is required** when the code can panic (division by zero, overflow, an array or range check, `unwrap`): define `export "C" fn zevic_panic(msg: *U8, len: CLongLong, file: *U8, line: CInt)`. It must not return.
- RISC-V 64 targets get `-mcmodel=medany` (kernels live at high addresses), and code is compiled with `noredzone` and without stack protector, as kernel code must.
- A package says the same in `zevic.toml`: a `[freestanding]` section (its presence makes the package freestanding; `kind` stays `"bin"`; a freestanding library is not supported yet) with the keys `target`, `linker_script`, `entry`, `cflags`, `ldflags`). `zevpm build` makes `build/<Name>.elf`; the `.s` and `.S` files in `native/` are assembled with it. `zevpm run` and `zevpm test` refuse such a package.

#### WebAssembly

`zevicc --target wasm32 prog.zev -o prog.wasm` (proposals 0017 and 0018) builds a WebAssembly module with the runtime (no C library) and our own collector. A program with `module Main` exports `main`; a module without `Main` is a library. Every `export "C"` function and the memory are exported. The host gives the module the imports `zevic.write`, `zevic.exit`, `zevic.time_ns` and `math.*`. The collector runs between two calls from the host: the host calls the exported `zevic_gc_collect()`. What needs an operating system (files, sockets, processes, threads) is a link error. `CLong` is 4 bytes. `--freestanding --target wasm32` builds a bare module (no runtime). `zevpm build --target wasm32` writes `build/wasm32/<Name>.wasm`.

### `zevicc bind`: a module from a C header

```
zevic bind sqlite3.h --module Sqlite3 --strip-prefix sqlite3_ --strip-prefix SQLITE_ -o src/Sqlite3.zev
```

clang reads the header, and `zevicc bind` writes a Zevic module: an `extern "C"` block with a public function for each C function (`sqlite3_open` is `Sqlite3.Open`), an `extern struct` for each plain struct, and `let` constants for enum values and for `#define`s that are numbers or strings. Only what the header itself declares is written, not what it includes.

- Types become C types: `int` is `CInt`, `const char *` is `CString`, `size_t` is `CSizeT`, a pointer to a struct that is not written (an opaque handle such as `sqlite3 *`) is `*CVoid`, a function pointer is `fn(...) -> ...`, an enum is `CInt`.
- `--strip-prefix` (can be given many times, the case does not matter) takes a prefix off the names. A name that would be a name of the prelude (`SQLITE_OK` is `Ok`) keeps its prefix (`SqliteOk`).
- What cannot be bound is listed in a comment at the end of the file: variadic functions, unions, bit fields, `long double`.
- A function that passes or returns a struct by value is bound through a C shim: a C function that takes pointers and calls the real one (`void zevic_shim_f(T *a, R *out) { *out = f(*a); }`), so the C compiler does the calling convention. The Zevic function has the plain signature. `zevicc bind` writes the shims to the file of `--shims file.c`, which is compiled with the program; `import C` does it by itself. A function that also takes a callback, or a parameter type that is an array or function pointer written inside a struct-by-value function, is listed as not bound.
- `-I`, `-D`: passed to clang. The module is plain text: edit it, or run `zevicc bind` again.

### `import C`: the header is the declaration

```
import C "sqlite3.h" as Sqlite3 strip "sqlite3_", "SQLITE_"

fn Main() {
    let v: CString = Sqlite3.Libversion()
}
```

`import C "header.h" as Name` does at compile time what `zevicc bind` writes to a file: clang reads the header and the module `C.Name` is made from it, used as `Name`. No file is written and no C is needed. `strip` lists prefixes to take off the names, as `--strip-prefix` does. The rules of the mapping (types, constants, what is not bound) are those of `zevicc bind`.

- The header is looked for next to the file that imports it, then relative to the current directory, then as `<header.h>` in the include directories (`-I`, `[native] include_dirs`) and the system's. `-D` flags of the build are given to clang.
- clang must be installed when a program says `import C`; programs that do not are not affected.
- The library still has to be linked: `-lsqlite3`, or `[native] libs`.
- `import C` and `extern` work together: use `extern` for the single function or for what the header does not give.

### The boundary with C

The rules for passing GC-managed memory to C are collected in "The boundary with the GC" in the chapter "C and C++ interop". The main points are:

- Passing the address of GC memory to C and using it only during the call is safe (during the call, the pointer on the stack keeps the area alive).
- When **C keeps it after the call**, put it in a `Handle` so that the GC does not collect it.
- Memory that was `malloc`ed is outside the GC. `free` is done on the C side.

## C and C++ interop

Zevic can call C functions and expose Zevic functions to C. C++ is used through functions wrapped in `extern "C"`. No header files are needed; you write `extern` declarations.

### Importing (extern)

```
import Zevic.Console

extern "C" {
    fn puts(s: CString) -> CInt
    fn abs(n: CInt) -> CInt
    fn getenv(name: CString) -> CString
}

fn Main() {
    let r: CInt = puts("hello".ToC())
    Console.Println("puts returned ${r.ToI32()}")
}
```

- Declare C functions with `fn` in an `extern "C" { ... }` block. No body is written.
- A declaration can be used inside that module. A name that starts with a capital letter is public like any other Zevic name, so `fn Sum(v: *CInt, n: CULong) -> CInt = "pt_sum"` can be called as `Lib.Sum(...)` from another module; write the alias form when you want that. A name written as the C name (lowercase) stays inside the module.
- `Null` can be passed where a callback (`fn(...)`) is expected, for the C functions that allow `NULL` there. It becomes a null function pointer. For the callbacks that C code defines by a number (`SQLITE_TRANSIENT` is `-1`, `SIG_IGN` is `1`), `Unsafe.CallbackAt<fn(...) -> ...>(-1)` gives that value; it must be a constant, and it can only be passed to C (`unsafe`).
- The name is the C name as it is (no mangling). To change the C name, give an alias in the form `fn Foo() -> CInt = "c_name"`.
- Calls are the same as for ordinary functions. But the parameters and the return value are **C types only**.

### Exporting (export)

```
import Zevic.Console

export "C" fn Greet(name: CString) -> CVoid {
    Console.Println("hello, ${String.FromC(name)}")
}
```

- A function marked `export "C"` is emitted with a name callable from C (no mangling).
- The parameters and the return value are C types only.
- An ordinary function has its name changed to the form `zevic_<Module>_<Name>`, and is not called directly from C.
- `Main` cannot be `export`ed.
- A Panic inside an `export`ed function ends the process (it does not return to C).
- `export`ing the same name in two places is an error.

### C types

There are types for all the basic types of C. The names start with `C`.

| Zevic type | C type | Notes |
| --- | --- | --- |
| `CChar` / `CSChar` / `CUChar` | `char` / `signed char` / `unsigned char` | `CChar` is the `char` of the implementation |
| `CShort` / `CUShort` | `short` / `unsigned short` |  |
| `CInt` / `CUInt` | `int` / `unsigned int` |  |
| `CLong` / `CULong` | `long` / `unsigned long` | the width differs between Windows and Linux |
| `CLongLong` / `CULongLong` | `long long` / `unsigned long long` |  |
| `CSizeT` / `CSSizeT` / `CPtrDiff` | `size_t` / `ssize_t` / `ptrdiff_t` |  |
| `CIntPtr` / `CUIntPtr` | `intptr_t` / `uintptr_t` |  |
| `CFloat` / `CDouble` | `float` / `double` |  |
| `CBool` | `_Bool` |  |
| `CString` | `const char*` | NUL-terminated |
| `CVoid` | `void` | can be written only as a return value |
| `*T` | `T*` | a pointer |

- The widths of the C types are decided by the compiler to match the C compiler of that platform.
- The signedness of `CChar` differs between implementations. If you need a sign, use `CSChar` or `CUChar`.

### Conversions (no implicit conversions)

Zevic types and C types are **not converted automatically**. Convert explicitly.

| Conversion | How to write it |
| --- | --- |
| `I32` to `CInt` | `x.ToCInt()` |
| `CInt` to `I32` | `c.ToI32()` |
| `I64` to `CLongLong` | `x.ToCLongLong()` |
| `CLongLong` to `I64` | `c.ToI64()` |
| `CLong` to `I64` | `c.ToI64()` |
| `CSizeT` to `U64` | `c.ToU64()` (on systems where the widths do not match, use the version that returns a `Result`) |
| `F64` to `CDouble` | `x.ToCDouble()` |
| `CDouble` to `F64` | `c.ToF64()` |
| `String` to `CString` | `s.ToC()` |
| `CString` to `String` | `String.FromC(c)` |

- A `CString` made with `.ToC()` is valid **only during the call**. If the C side keeps it, copy it outside the GC with `NewString`.
- `String.FromC(c)` **copies** the content of `c`, checks it as UTF-8 and makes a `String`. When it is not UTF-8, it is not a Panic; use `String.FromCLossy(c)` (it turns invalid bytes into `U+FFFD`).
- For conversions that can go out of range (`CLong` to `CInt` and so on), there are `ToCInt()`, which returns a `Result`, and `ToCIntWrap()`, which wraps around.

### Pointers

```
extern "C" {
    fn memcpy(dst: *CVoid, src: *CVoid, n: CSizeT) -> *CVoid
    fn qsort(base: *CVoid, n: CSizeT, size: CSizeT, cmp: fn(*CVoid, *CVoid) -> CInt) -> CVoid
}
```

- A pointer is written `*T`. `*CVoid` is `void*`.
- A pointer is passed to C functions and received from them. Its content is read and written with `*p`, only in `unsafe` (see Unsafe): `let v: I64 = *p`, `*p = v`, `*p += 1` (the same as `p.Read(0)` and `p.Write(0, v)`). `*p` can be used as a prefix operator on any expression of a pointer type, such as `*p.Offset(2)` (`*(p.Offset(2))`). The type pointed to has the limits of `Read` and `Write` (no `String`, class or `Array`).
- Pointers can be compared (`==`), including with `Null`. `Null` is a constant that can be used only for pointer types.
- The address of the start of an `Array<T>` is obtained with `a.Ptr()`. This value is valid **only during the call** (the GC does not move memory, so the position does not change, but it becomes stale when the array grows).
- For callbacks, Zevic functions (those that do not capture a closure) can be passed as `fn` types. Lambdas that capture cannot be passed.

### Variadic arguments

To import a C function with variadic arguments such as `printf`, use `...`.

```
extern "C" {
    fn printf(fmt: CString, ...) -> CInt
}

printf("%d %s\n".ToC(), 42.ToCInt(), "x".ToC())
```

- Only C types can be passed for the `...` part.
- Zevic's `Printf` is something else: it checks the types and the number of the format arguments at compile time (see the chapter on the standard library).

### extern struct

You can declare a type with the same layout as a C struct.

```
extern "C" {
    struct Point { X: CInt, Y: CInt }
    fn Move(p: *Point, dx: CInt) -> CVoid
}

mut p: Point = Point.New(1, 2)
Move(&p, 10.ToCInt())
```

- The layout and padding follow the same rules as the C compiler.
- Fields can be only C types or other `extern struct`s.
- An `extern struct` is a value type like `struct`. A pointer can be taken with `&p` (only of a `mut` variable).
- `union`s and bit fields are not handled.

### The boundary with the GC

The GC does not know **that a pointer passed to the C side has been stored in C memory**. To make C hold memory managed by the GC, follow these rules.

| Situation | Rule |
| --- | --- |
| Used only during the call | it can be passed as it is |
| The C side keeps it after the call | put it in a `Handle` and pass the number of the Handle (`CULong`). When finished, call `h.Release()`. |
| The C side keeps a string | copy it outside the GC (`malloc`) with `NewString(s)`. `free` it on the C side. |
| Receiving memory that C `malloc`ed | handle it as a `CString`, copy it with `String.FromC`, and `free` the original |

```
let h: Handle<Counter> = Handle.New(counter)    // registered so that the GC does not collect it
RegisterCallback(h.Id())                        // pass the number to C
...
h.Release()                                     // remove it when no longer needed
```

- `Handle<T>` registers the reference of a `class` in a table where it can be put in and taken out by number. While it is in the table, the GC does not collect it.
- A number that comes back from the C side is turned back into an `Option<T>` with `Handle.Get<T>(id)`.

### zevic.h

- A package that has `export "C"` functions generates **`zevic.h`** at build time (`build/include/<package>.h`).
- From C, use it by `#include`ing that header.
- If the header is not needed, set `header = false` in `zevic.toml`.

### Building and linking

```
zevicc hello.zev native/hello.c -o hello
```

- Files listed on the command line are handled according to their **extension** (the table below).
- In a package, the files under `native/` are added to the build automatically.
- In `[native]` of `zevic.toml`, write the libraries to link and the search paths. `zevpm` turns them into `-l`, `-L`, `-I` and `-D` for `zevic`; `lib_dirs` and `include_dirs` are relative to the package that names them (a dependency's too), and the `[native]` of the dependencies is used as well.

```
[native]
libs = ["m", "sqlite3"]
lib_dirs = ["/opt/lib"]
include_dirs = ["native/include"]
defines = ["FOO=1"]
```

### Extensions and languages

| Extension | Handling |
| --- | --- |
| `.zev` | Zevic source |
| `.c` | C (compiled with `clang`) |
| `.cpp` `.cc` `.cxx` | C++ (compiled with `clang++`) |
| `.m` `.mm` | Objective-C / C++ (macOS only) |
| `.s` `.S` | assembly (`clang`) |
| `.o` `.obj` `.a` `.lib` `.so` `.dylib` `.dll` | linked as they are |

- For C++ files, Zevic can call only the functions wrapped in `extern "C"` (C++ name mangling, classes and templates are not handled directly).
- When C++ is included, `clang++` is used for linking, and the C++ standard library is linked too.
- The external compiler for each language can be given with the `CC` and `CXX` environment variables, or with `--cc` and `--cxx`.
- It is built so that external languages can be added by adding one line to the table of extensions.

### The native/ directory

```
myapp/
  zevic.toml
  src/
    Main.zev
    Sqlite.zev          // extern declarations and the wrapper
  native/
    wrapper.c
    wrapper.cpp
    include/wrapper.h
```

- C/C++ files in `native/` are each compiled automatically at `zevpm build`.
- Subdirectories under `native/` are searched recursively too.
- Put headers in `native/include/` (the default of `include_dirs`).
- A `.c` and a `.cpp` with the same name give the same `.o`, so do not let the names overlap.

### Style guidelines

- Gather the `extern` declarations of external functions **in one module**, and publish them through wrapper functions on the Zevic side that use `Result` and Zevic types.
- Do not show C types to other modules (users do not need to be aware of C types).
- The `Zevic.C` module has tools such as the conversions of C types, `Handle`, `NewString` and `Free`.

## Standard library, first batch

The first things to implement are Core, Array, Map, Console and C. Names start with `Zevic.`, as in `Zevic.Core`. The types of Core and the prelude can be used without `import`.

### Naming rules of the standard library

The standard library follows these rules, and a new module is expected to.

- **Counting**: `Len` is the number of elements (`Array`, `Map`, `String`, a cache); `Count` is the number of elements that have some property (the set bits of a `Bitset`, the matches of `Text.Count`); `Capacity` is how many it can hold; `Size` is a number of bytes (`Fs.Size`).
- **Asking**: `Contains` asks about a value or a key in a collection (`Array`, `Map`, `Set`, `Bitset`); `Has` asks about a named item of a configuration (`Config.Has`, `Ini.HasSection`); `IsX` is a question about the value itself (`IsEmpty`, `IsFile`).
- **Changing and not changing**: a method with `mut` changes the value (`Sort`, `Reverse`, `Push`); the functions that return a new value have the form of an adjective or a noun (`Sorted`, `Reversed`, `Slice`). A function of a module such as `Text.Reverse` never changes its argument.
- **To text**: `Stringify` writes data in a format for programs (`Json`, `Toml`, `Yaml`, `Csv`); `Render` lays out something for people (`Table`, `Template`, `Pretty`, `Metrics`); `Format` fills a template (`Text.Format`); `ToString` is the plain text of one value.
- **From text**: `Parse` reads a format for programs; `Convert.StringToI64` and its relatives read one number.
- **Reading and writing**: a pair of names has the same stem: `ReadAll`/`WriteAll` (a whole `String`), `ReadBytes`/`WriteBytes`, `ReadLines`/`WriteLines`.
- **Adding**: `Push` (the end of an `Array`), `Set` (a key of a `Map`), `Add` (to a set or a table), `Put` (to a cache, which may drop an old entry), `Append` (to the end of a file or a builder).
- **Errors**: see `ErrorKind` in Core for which kind to return. The message says where first and what is wrong after a colon: a position (`3:7: expected a number`), a path (`user.tags[2]: is missing`), or the thing that is wrong (`number "abc": found a character that is not a digit`, `uuid "x": not hexadecimal`). Messages may be improved in any release; programs should test the kind, not the text.

### Core

```
Panic(msg: String) -> Never
Assert(cond: Bool, msg: String)

// integers (I8 to I64, U8 to U64)
x.ToString() -> String
x.ToF64() -> F64                 // a conversion that cannot fail
x.ToI64() -> I64                 // to a wider type a value is returned
x.ToI32() -> Result<I32, Error>  // to a narrower type, Err when out of range
x.ToI32Wrap() -> I32             // out of range wraps around
x.WrapAdd(y) / WrapSub(y) / WrapMul(y)   // operations that wrap around
x.Abs() -> the same type  x.Min(y)  x.Max(y)  x.Clamp(lo, hi)

// floating point (F32, F64)
x.ToI32() -> Result<I32, Error>  // the fractional part is cut off. NaN and out of range are Err
x.IsNaN() -> Bool  x.IsInf() -> Bool

// String (UTF-8, immutable, positions are in bytes)
s.Len() -> I64                   // number of bytes
s.CharCount() -> I64             // number of characters
s.IsEmpty() -> Bool
s.ToI32() -> Result<I32, Error>  // ToI64, ToF64 and so on likewise
s + t,  s == t,  s < t

// Bool / Char
x.ToString() -> String

// Option<T>
o.IsSome() / o.IsNone() -> Bool
o.Unwrap() -> T                  // Panic for None
o.UnwrapOr(d: T) -> T
o.OkOr(e: Error) -> Result<T, Error>

// Result<T, Error>
r.IsOk() / r.IsErr() -> Bool
r.Unwrap() -> T                  // Panic for Err
r.UnwrapOr(d: T) -> T
r.Context(msg: String) -> Result<T, Error>
r.MapErr(f: fn(Error) -> Error) -> Result<T, Error>

// Error
Error.New(kind: ErrorKind, message: String) -> Error
e.Kind() / e.Message() / e.Cause()
```

- `Min`, `Max` and `Clamp` can be used on all `Comparable` types.
- For the rules of conversion see the chapter "Types": a conversion that cannot fail returns a value, and a conversion that can fail returns a `Result`.
- The names of the `Wrap*` family are settled as WrapAdd, WrapSub and WrapMul. Use them only when you do not want a Panic on overflow.

### Array

```
[1, 2, 3]                          // a literal
Array<T>.New() -> Array<T>
a.Len() -> I64
a.IsEmpty() -> Bool
a[i] / a[i] = x                    // out of range is a Panic
a.Get(i: I64) -> Option<T>
a.First() / a.Last() -> Option<T>

// changing (can be called only from a mut variable)
mut fn Push(x: T)
mut fn Pop() -> Option<T>
mut fn Insert(i: I64, x: T)        // out of range is a Panic
mut fn RemoveAt(i: I64) -> T       // out of range is a Panic
mut fn Clear()
mut fn Reverse()
mut fn Sort()                      // T: Comparable
mut fn Extend(other: Array<T>)
// returns a new array
a.Slice(from: I64, to: I64) -> Array<T>
a.Concat(other: Array<T>) -> Array<T>
a.Map<U>(f: fn(T) -> U) -> Array<U>
a.Filter(f: fn(T) -> Bool) -> Array<T>

// searching and aggregating (the default implementation of Iterable)
a.Contains(x: T) -> Bool           // T: Equatable
a.IndexOf(x: T) -> Option<I64>     // T: Equatable
a.Find / Any / All / Count / Reduce / Each / EachIndexed
a.Join(sep: String) -> String      // for an Array<String>

a.Ptr() -> *T                      // for C interop. Valid only during the call
```

- Lengths and positions are `I64`.
- `Sort` is a stable sort. Comparison uses `Compare`.
- The ranges `0..n` and `0..=n` are `Iterable<I64>` and can be used in `for`.

### Map

```
Map<K, V>.New() -> Map<K, V>       // K: Hashable
m.Len() -> I64
m.Get(k: K) -> Option<V>
m[k]                               // Panic if missing
m.Contains(k: K) -> Bool
m.Keys() / m.Values() -> Array
mut fn Set(k: K, v: V)
mut fn Remove(k: K) -> Option<V>
mut fn Clear()
for ((k, v) in m) { ... }          // in insertion order
```

- The order of iteration is the **order of insertion**.
- Changing the `Map` during iteration is a Panic.
- `Set<T>` is provided too (`Add`, `Contains`, `Remove` and `Len`).

### Console

```
Print(s: String)
Println(s: String)
Printf(fmt: String, ...)           // %d %x %X %o %b %f %e %g %s %c %t %v %%, with flags, width and precision
Eprint / Eprintln / Eprintf        // standard error output

ReadLine() -> Option<String>       // without the newline. EOF is None
Read() -> Option<Char>             // one character. EOF is None
ReadAll() -> String
Prompt(msg: String) -> Option<String>   // show the message, then ReadLine
```

- If output fails, nothing happens (they return `Unit`). A failure of input is `None`, as EOF.
- The format of `Printf`, `Eprintf` and `Text.Format` is a string literal, and the types and the number of the values are **checked at compile time**. They share one table:

  | Specifier | Takes | Shows |
  |---|---|---|
  | `%d` | any integer | decimal; as the type says (a `U64` is never shown as negative) |
  | `%x` `%X` `%o` `%b` | any integer | hexadecimal (lower, upper case), octal, binary; the bits of the type's width (`-1: I32` is `ffffffff`) |
  | `%f` `%e` `%g` | `F32`, `F64` | fixed, exponent, shortest of the two |
  | `%s` | `String` | the text |
  | `%c` | `Char` | the character |
  | `%t` | `Bool` | `true` or `false` |
  | `%v` | integer, decimal number, `String`, `Char`, `Bool` | the notation that fits the type (`%d`, `%g` or `%f` with a precision, `%s`, `%c`, `%t`) |
  | `%%` | | `%` |

  Flags (`-` `+` space `0` `#`), a width and a precision go between `%` and the letter, as in C. `#` adds `0x`, `0` or `0b` before a non-zero number. A precision is the least number of digits (integers) or the number of decimals (`%f`), or the longest text (`%s`). `%d` accepts every width of integer (decided from the type).
- `%u` and `%{Type}` (`%{I32}`, ...) are errors (they were deprecated in 0.9.1 and removed in 0.11.0): use the letter, and convert the value to the type where the exact type matters.
- `Text.Format(fmt, ...) -> String` uses the same format as `Printf` and returns a `String` without printing.
- String interpolation `"${x}"` calls `x.ToString()`.

### C

```
Types: CChar CInt CLong CSizeT CFloat CDouble CString CVoid ... (see the table in the chapter "C and C++ interop")
x.ToCInt() / c.ToI32()             // conversions
s.ToC() -> CString
String.FromC(c: CString) -> String
String.FromCLossy(c: CString) -> String
NewString(s: String) -> CString    // copied with malloc (free it on the C side)
Free(p: *CVoid)
Handle<T>.New(x: T) -> Handle<T>   // h.Id() / h.Release() / Handle.Get<T>(id)
```

## Standard library, second and third batches

After the first batch works, the second and third batches are implemented in that order. Here the role of each module and the policy for the main APIs are written. The detailed list of functions is decided just before implementation.

### Second batch

| Module | Role | Main APIs (policy) |
| --- | --- | --- |
| `Zevic.Fs` | files and directories | `ReadAll(path)`, `WriteAll(path, s)`, `Open(path, mode)`, `Exists(path)`, `List(dir)` and `Remove(path)`. All return a `Result`. A `File` is closed with `Close()` in a `defer`. |
| `Zevic.Text` | string operations | `Split`, `Join`, `Trim`, `Replace`, `StartsWith`, `EndsWith`, `Contains`, `ToUpper`, `ToLower` and `Lines`. Positions are in bytes. |
| `Zevic.Math` | mathematics | `Sqrt`, `Sin`, `Cos`, `Tan`, `Pow`, `Log`, `Exp`, `Floor`, `Ceil` and `Round`, and the constants `Pi` and `E` |
| `Zevic.Time` | time | `Now()`, `Duration` and `Sleep(d)`, and measuring elapsed time |
| `Zevic.Env` | environment | `Get(name)`, `Set(name, v)`, `ProgramName()`, `Exit(code)` and `RawArgs()` |
| `Zevic.Process` | starting external processes | `Run(cmd, args)` returns the exit code and the output as a `Result`. It is in the second batch because self-hosting calls `clang` and `git`. |

- `Fs` is made as a thin wrapper that calls the C runtime through `extern "C"`, and turns `errno` into an `ErrorKind` and a `Result`.
- Differences between OSes (Windows and POSIX) are absorbed by the bundled `.c` files.
- `Env.Exit` returns `Never`.

### Third batch

| Module | Role |
| --- | --- |
| `Zevic.Net` | TCP and UDP sockets (HTTP is in the packages `Curl` and `Httpd`) |
| `Zevic.Thread` | OS threads (the base of `Async`) |
| `Zevic.Async` | tasks, channels and mutexes, built on `Thread` |
| `Zevic.BigInt` | arbitrary-precision integers (the `BigInt` type) |
| `Zevic.Json` | reading and writing JSON |
| `Zevic.Random` | random numbers |
| `Zevic.Path` `Zevic.Bytes` `Zevic.Chars` | path operations, byte strings (`Array<U8>`), classification and conversion of characters (`Char`) (v0.4.1) |
| `Zevic.Encoding` `Zevic.Digest` | hex, Base64 and URL encoding; CRC-32, Adler-32, SHA-256 and HMAC-SHA-256 (v0.4.1) |
| `Zevic.DateTime` `Zevic.Log` `Zevic.Cli` | dates and times (fixed offsets), logging, parsing command-line arguments (v0.4.1) |
| `Zevic.Regex` `Zevic.Csv` `Zevic.Toml` | regular expressions (a Pike VM), CSV (RFC 4180), TOML 1.0 (v0.4.1) |
| `Zevic.Deflate` `Zevic.Zlib` `Zevic.Gzip` `Zevic.Zip` `Zevic.Tar` | compression and decompression, reading and writing zip and tar archives (with zip-slip protection) (v0.4.1) |
| `Zevic.Test` | assertions for tests (see the chapter on tests). Implemented in stage 6. |

- **Concurrency** uses OS threads ([proposal 0002](../proposals/0002-async.md)). `Thread` holds the threads themselves, and `Async` builds tasks, channels and mutexes on top of them.
- **`BigInt`** is not a language type. Operators are not overloaded for it, so arithmetic is written with methods. The type is `BigInt.BigInt` (module `Zevic.BigInt`, the same form as `Random.Rng`). It implements `Equatable` (`==`) and `Comparable` (`Compare`). On a struct or class that implements `Comparable`, `<`, `<=`, `>` and `>=` call its `Compare` method and compare the result with 0.
- All the modules in this table are implemented. The function names below are the implemented ones. If they change later, this block is updated too.

```
// Zevic.Thread (OS threads; implemented)
Thread.Spawn(f: fn() -> Unit) -> Thread.Thread    // Thread.Thread is the class of a thread
t.Join()                                          // waits for the end; t is declared with mut. Joining twice is a Panic
Thread.Yield()

// Zevic.Net (TCP and UDP; implemented, see the chapter on the standard library)
Net.Connect(host: String, port: I64) -> Result<TcpStream, Error>
Net.Listen(host: String, port: I64) -> Result<TcpListener, Error>
l.Accept() -> Result<TcpStream, Error>
s.ReadString(max: I64) / s.ReadBytes(max: I64) -> Result<..., Error>   // 0 bytes means the peer has closed
s.WriteString(s: String) / s.WriteBytes(b: Array<U8>) -> Result<Unit, Error>
Net.BindUdp(host: String, port: I64) -> Result<UdpSocket, Error>
u.SendString(host: String, port: I64, data: String) -> Result<Unit, Error>
u.Receive(max: I64) -> Result<Packet, Error>       // Packet has Text(), Bytes(), FromHost() and FromPort()

// Zevic.BigInt (arbitrary-precision signed integers; values are immutable)
BigInt.FromI64(x: I64) -> BigInt.BigInt
BigInt.Parse(s: String) -> Result<BigInt.BigInt, Error>  // decimal; an optional + or - comes first
b.ToString() -> String
b.ToI64() -> Result<I64, Error>                   // Err when out of range
a.Add(b) / a.Sub(b) / a.Mul(b) -> BigInt.BigInt
a.Neg() / a.Abs() / a.IsZero()
a.DivRem(b) -> (BigInt.BigInt, BigInt.BigInt)    // quotient truncated toward 0; the remainder has the sign of a; division by 0 is a Panic
a.Pow(e: I64) -> BigInt.BigInt                    // e < 0 is a Panic
a == b   a.Compare(b) -> I32                      // via Equatable and Comparable
```

### Fourth batch (v0.9.0)

All pure Zevic, no C code. Each module is in `stdlib/Zevic/<Name>/<Name>.zev`.

| Module | Role |
| --- | --- |
| `Zevic.Bits` | counting, rotating and swapping bits and bytes, powers of two, alignment (`CountOnes`, `RotateLeft`, `SwapBytes32`, `AlignUp`, ...). Positions and counts are `I32`. |
| `Zevic.Bitset` | a set of small whole numbers in 64-bit words (`Set`, `Contains`, `Count`, `Capacity`, `Next`, `Union`, ...) |
| `Zevic.Deque` | a double-ended queue in a ring buffer (`PushFront`, `PushBack`, `PopFront`, `PopBack`) |
| `Zevic.Heap` | a priority queue; `Pop` gives the smallest by `Compare` |
| `Zevic.Lru` | a cache that drops the least recently used entry |
| `Zevic.Semver` | semantic versions: `Parse`, ordering by semver.org, `Matches("^1.2", v)` for ranges (`^ ~ >= > <= < =`, `*`) |
| `Zevic.Uuid` | UUID v4 and v7 (from `Random.Rng`), `Parse`, `ToString`, ordering |
| `Zevic.Url` | `Parse`, `ToString`, `Resolve` (RFC 3986), query parameters, `BuildQuery` |
| `Zevic.Glob` | wildcard patterns `* ** ? [a-z] [!x]`; `Match` and `Find` |
| `Zevic.Ini` | INI files: sections, `=` or `:`, quoted values, `Get`/`GetI64`/`GetBool`, `ToString` |
| `Zevic.Utf16` | UTF-16 units and bytes (with byte order mark), surrogate pairs |
| `Zevic.Html` | `Escape`, `Unescape` (named and numeric references), `StripTags` |
| `Zevic.Stats` | mean, median, percentile, variance, standard deviation, correlation, mode, linear fit |
| `Zevic.NdArray` | arrays of numbers with a shape (like NumPy): `Zeros`, `Ones`, `Arange`, `Linspace`, `Eye`, `Reshape`, `Transpose`, `MatMul`, `Dot`, `Det`, `Inverse`, `Solve`, `SumAxis`, `Var`, `Std`, `CumSum`, `Concat`, `VStack`, `RandomNormal`, elementwise operations, a vector added to every row |
| `Zevic.Sim` | discrete-event simulation (like SimPy): `Environment` (the clock, `Schedule`, `Run`), `Resource` (`Request`, `Release`, `Utilization`), `Container`, `Store<T>`, `Monitor`, `Every`, `Exponential`, `Steps` |
| `Zevic.Diff` | the shortest edit script between two sequences (Myers); `Lines`, `Unified` (the `diff -u` form) |
| `Zevic.Ansi` | terminal colors and styles, `Strip`, `Width`, `Enabled` (`NO_COLOR`) |
| `Zevic.Table` | text tables with aligned columns: plain, boxed, Markdown |
| `Zevic.Rational` | exact fractions of `I64`: arithmetic, `Floor`/`Ceil`/`Round`, `Parse` |
| `Zevic.Template` | `{{name|filter}}` text templates with `{{#if}}` and `{{else}}` |

More functions were added to existing modules: `Encoding` (Base32, `Hexdump`), `Digest` (MD5, SHA-1, SHA-384, SHA-512, FNV-1a, `HmacSha1`, `HmacSha512`), `Time` (`FormatDuration`, `ParseDuration`).

### Fifth batch (v0.9.1)

All pure Zevic, no C code.

| Module | Role |
| --- | --- |
| `Zevic.Seq` | more array functions: `Window`, `Pairwise`, `Flatten`, `Interleave`, `Rotate`, `Product`, `Combinations`, `Permutations`, `PowerSet`, `Transpose`, `Scan`, `Frequencies`, `Dedup`, `RunLengths`, `RangeStep`, `Sum`, `Multiply`, ... |
| `Zevic.Fmt` | numbers and text for people: `Bytes` (`1.5 KiB`), `Thousands`, `Ordinal`, `Plural`, `Percent`, `Ago`, `ListJoin`, `Roman`, `Wrap`, `Indent`, `Dedent` |
| `Zevic.Cache` | a cache whose entries expire (time to live per entry, `GetOrCompute`, `Purge`); the clock can be replaced for tests |
| `Zevic.Retry` | try again with a growing delay: `Policy`, `Run`, `RunWith` (own wait function, `ShouldRetry`) |
| `Zevic.Bench` | measure a function: `Run` gives the shortest, median and mean time of one run |
| `Zevic.Id` | ULID (`Ulid`, `UlidAt`), `NanoId`, base 62 numbers |
| `Zevic.Yaml` | YAML for configuration files into `Json.Value`: block and flow collections, quoted and block text, comments; anchors, tags and several documents are an error; `Stringify` |
| `Zevic.Markdown` | Markdown to HTML: headings, paragraphs, lists, block quotes, code, emphasis, links, images; raw HTML is escaped, `javascript:` links are dropped |
| `Zevic.Config` | settings from JSON, YAML, TOML and INI files, environment variables and command line arguments in one place; keys like `server.port`, `GetI64`, `GetBool`, `Sub`, `Overlay` |

`Option` and `Result` have more methods: `Map`, `AndThen`, `Filter`, `Or`, `OrElse`, `UnwrapOrElse`, `Expect` (and, on `Result`, `MapErr`, `Ok()`, `Err()`).

### Sixth batch (v0.10.0)

All pure Zevic, no C code.

| Module | Role |
| --- | --- |
| `Zevic.Parse` | parser combinators over text: `Str`, `Ch`, `Satisfy`, `Digits`, `Int`, `Float`, `Ident`, `Token`, `QuotedString`, `Eof`, and the methods `Map`, `AndThen`, `Then`, `Skip`, `Between`, `Or`, `Many`, `Many1`, `SepBy`, `Optional`, `Named`, `Lexeme`; `ChainLeft` for operators; errors read `line:col: expected X, found Y` |
| `Zevic.Schema` | checks that a `Json.Value` has an expected shape: `String`, `Number`, `Integer`, `Bool`, `List`, `Object`, `OneOfSchemas`, with `MinLen`, `MaxLen`, `Between`, `Matches`, `OneOf`, `Nullable`, `Strict`; `Validate` lists every violation with its path, `Check` makes them one error |
| `Zevic.Unit` | `10MB`, `1.5GiB`, `250ms`, `2h30m`: `ParseBytes`, `FormatBytes`, `ParseDuration` (milliseconds), `FormatDuration` |
| `Zevic.Mime` | media type from a path or extension and back; `IsText` |
| `Zevic.Cookie` | the `Cookie` and `Set-Cookie` headers: `ParseHeader`, `Lookup`, `ParseSetCookie`, and `Make(...).Path(..).MaxAge(..).Secure().HttpOnly().SameSite(..).Format()` |
| `Zevic.Color` | `#rgb`, `#rrggbb`, `rgb(r, g, b)`; `Mix`, `Lighten`, `Darken`, `Invert`, `Luminance`, `Hsl`, `FromHsl` |
| `Zevic.Prop` | property testing with a fixed seed: `Ints`, `IntLists`, `Strings`; a failing input is shrunk |
| `Zevic.Metrics` | counters, gauges and histograms in a `Registry`; `Render` writes the Prometheus text format |
| `Zevic.Cron` | five-field cron schedules: `Parse`, `Matches`, `Next` |
| `Zevic.Pretty` | a pretty printer: `Text`, `Line`, `SoftLine`, `HardLine`, `Concat`, `Nest`, `Group`, `Join`, `Bracketed`, `Render(doc, width)` |

### Naming rules

- Types are capitalized nouns, and operations are verbs.
- Conversions are `ToXxx`. Conversions and creation that can fail (`Open`, `Parse`) return a `Result`.
- Functions that return a Boolean start with `Is` or `Has`.
- Methods that change something are `mut fn`.
- Strings are fixed to UTF-8. Paths are also handled as UTF-8.

## zevic (the compiler)

`zevic` is the command of the compiler. It turns Zevic source into LLVM IR, compiles and links it with `clang`, and makes an executable.

### Usage

```
zevicc hello.zev -o hello                 # build
zevicc hello.zev native/a.c -o hello      # together with C
zevicc hello.zev --emit-ll -o hello.ll    # emit only the LLVM IR
zevicc --version
```

| Option | Meaning |
| --- | --- |
| `-o <file>` | the output file |
| `--emit-ll` | stop at LLVM IR (text) |
| `-O0` `-O1` `-O2` | optimization level (the default is `-O1`) |
| `-g` | debug information |
| `-l<name>` `-L<dir>` `-I<dir>` `-D<k=v>` | options for linking and C |
| `--cc <path>` `--cxx <path>` | specify the external compilers |
| `--test` | build an executable for tests |
| `--target <name>` | build for another system (see "Cross-compilation") |
| `--sysroot <dir>` | the headers and libraries of that system (also `ZEVIC_SYSROOT`) |

### The flow of compilation

1. **Parsing**: lexing and parsing build the AST.
2. **Name resolution**: follow `module` and `import` and connect names. Circular `import`s are detected.
3. **Type checking**: check the types, infer generics, and check the exhaustiveness of `match` and the immutability of `let`.
4. **Monomorphization**: expand generics for each type used.
5. **Lowering**: turn closures into functions and environments, and expand `defer` and `?`.
6. **Emitting**: make the whole program **one `.ll`** (textual LLVM IR).
7. **Building**: `clang` compiles the `.ll` and the C/C++ files and links them with the runtime.

- The whole program is compiled at once (whole-program compilation). Separate compilation per module and incremental builds are not done for now.
- LLVM IR is emitted directly as text. There is no dependence on the C++ API or the libraries of LLVM.
- The approach of generating C from Zevic source is not taken.

### The external tool (clang)

- **clang 15 or newer** is required (it must be able to read textual LLVM IR, and pointer types must be opaque).
- `clang` is looked for in this order:
  1. the path given with `--cc`
  2. the environment variable `ZEVIC_CLANG`
  3. `clang` on `PATH`
  4. the usual install locations (`C:\Program Files\LLVM\bin` on Windows, Homebrew on macOS, `/usr/lib/llvm-*/bin`)
- When it is not found or the version is old, it prints how to install it (`winget install LLVM.LLVM`, `apt install clang`, `brew install llvm`) and exits.
- On Windows the MSVC libraries are needed, so the Visual Studio Build Tools are assumed to be installed.
- **`zig cc`** is accepted in place of clang: when the compiler given with `--cc` or `ZEVIC_CLANG` is a program named `zig`, it is run as `zig cc`, and the LLVM triples that `zevic` passes become zig targets. It is not searched for on `PATH`; see the next section.

### Cross-compilation

`--target <name>` builds for another system. `<name>` is one of the names below, `host` (the machine the compiler runs on, the default), or a full LLVM triple.

| Name | Triple | Executable |
| --- | --- | --- |
| `linux-x64` | `x86_64-unknown-linux-gnu` | `app` |
| `linux-arm64` | `aarch64-unknown-linux-gnu` | `app` |
| `macos-x64` | `x86_64-apple-darwin` | `app` |
| `macos-arm64` | `arm64-apple-darwin` | `app` |
| `windows-x64` | `x86_64-pc-windows-msvc` | `app.exe` |
| `windows-arm64` | `aarch64-pc-windows-msvc` | `app.exe` |

- The target decides the size of `CLong` (4 on Windows, 8 elsewhere), the suffix of the executable (`.exe`), and the system libraries that are linked (`-lws2_32` on Windows). The runtime objects are cached per target. Linking uses lld.
- The LLVM IR carries no `target triple` line; clang is given `--target=<triple>`.
- `zevic` does not ship the C headers and libraries of the target. They come from, in this order: `--sysroot` or `ZEVIC_SYSROOT`; the compiler named by `--cc` or `ZEVIC_CLANG` (**Zig** carries them for Linux, Windows and macOS); the Zig that `install.sh --with-zig`, `install.ps1 -WithZig` or the Windows setup put in `<home>/zig/`, which is used when `--target` is given and no compiler is named; the cross packages of the system (on Debian, `gcc-aarch64-linux-gnu`, with `clang --gcc-install-dir=/usr/lib/gcc-cross/aarch64-linux-gnu/<version>` in a wrapper given as `ZEVIC_CLANG`).
- With Zig, Windows targets use the MinGW ABI (`x86_64-windows-gnu`), not MSVC. Zevic code is not affected; a C library built for MSVC cannot be linked. A package with C++ files cannot be built with Zig.
- `--target` cannot be combined with `--test`, since the program cannot run here.
- Building for macOS needs the macOS SDK or Zig; the SDK is not shipped.
- In `zevpm`, `zevpm build --target <name>` writes to `build/<name>/`; `run` and `test` refuse `--target`. A `[native]` library is searched for in the sysroot of the target.

### The runtime

- The runtime (`zevic_alloc`, strings, `Array`, `Map`, Panic and the body of `Printf`) is **written in C**. It is bundled with the compiler and compiled together at every build.
- The sources of the Boehm GC are bundled too (users do not need to install a GC).
- The names of the runtime functions that generated code calls all start with `zevic_`.

### Rules for generated code

| Zevic | LLVM IR |
| --- | --- |
| `I8` to `I64` / `U8` to `U64` | `i8` to `i64` (the sign is distinguished by the instruction) |
| `F32` / `F64` | `float` / `double` |
| `Bool` | `i1` (`i8` in memory) |
| `String` | `{ ptr, i64 }` (a pointer to the bytes and the length). The content is placed with a trailing NUL. |
| `class` | a `ptr` to a struct on the GC heap |
| `struct` / `enum` | a tagged struct held as a value |
| `interface` type | `{ ptr, ptr }` (the object and the function table) |
| `fn` type (function value) | `{ ptr, ptr }` (the function and the environment) |
| `Unit` | a type of size 0 (`void` as a return value) |

- Integer arithmetic is made with instructions that check for overflow (`llvm.sadd.with.overflow` and so on), and calls `Panic` when it happens.
- Range checks of arrays and maps are also put into the generated code.
- Names take the form `zevic_<Module>_<Name>` (periods become `_`). `export "C"` and `extern` are kept as they are.

### Error display

- An error shows the file name, line and column and the offending line, and explains the cause in one sentence.
- Errors that can be reported are reported together in one run (it does not stop at the first one).
- Exit codes: success `0`, compile error `1`, failure of an external tool `2`.

## zevpm

`zevpm` is the command for managing packages and builds. Use `zevpm` for everyday development, and use `zevic` directly only to try a single file.

### Commands

| Command | Meaning |
| --- | --- |
| `zevpm new <name>` | create a new package (`--lib` for a library) |
| `zevpm init` | make the current directory a package |
| `zevpm build` | build (`--release` to optimize) |
| `zevpm run [-- args]` | build and run |
| `zevpm test` | run the tests |
| `zevpm fmt` | format (calls `zevfmt`) |
| `zevpm clean` | delete `build/` |
| `zevpm get <repo>` | add a dependency and fetch it |
| `zevpm remove <name>` | remove a dependency |
| `zevpm update [name]` | bring dependencies up to date |

### Directory structure

`zevpm new myapp` creates the following structure.

```
myapp/
  zevic.toml          package settings
  zevic.lock          the fixed versions of the dependencies (commit it)
  src/
    Main.zev          module Main
  native/             C/C++ (only when needed)
  tests/              (optional) integration tests
  build/              generated files (do not commit)
  .gitignore
```

- With `--lib`, `src/<Name>.zev` is made instead of `src/Main.zev`.
- In `build/`, the `.ll`, the `.o`, the executable and `include/` are made.
- `.gitignore` lists `build/`.

### zevic.toml

```
[package]
name = "MyApp"
version = "0.1.0"
kind = "bin"            # "bin" or "lib"
zevic = ">=0.5"

[deps]
JsonPlus = { git = "https://github.com/someone/jsonplus", tag = "v1.2.0" }
LocalLib = { path = "../locallib" }

[native]
libs = ["m"]
```

- `name` is PascalCase. It becomes the first part of the `module` names.
- `version` is `major.minor.patch`.
- A dependency in `[deps]` is given with `git` (exactly one of `tag`, `branch` and `rev`) or with `path`.

### zevpm get

```
zevpm get github.com/someone/jsonplus@v1.2.0
zevpm get someone/jsonplus            # the GitHub short form
```

- It fetches from a **GitHub repository** by default, with `git clone --depth 1`.
- What is fetched is cached in `~/.zevpm/`. The same version is not fetched again and again.
- A line is added to `[deps]` of `zevic.toml`, and the commit hash is recorded in `zevic.lock`.
- When no tag is given, the latest commit of the default branch is used. Using a tag is recommended.
- There is no registry. Version resolution (when several dependencies ask for different versions of the same package) is not done either. A conflict is an error, and the user chooses.
- Dependencies of dependencies (transitive dependencies) are fetched in the same way.
- The `native/` of a dependency is also added to the build automatically.
- This command needs `git`.

### Output

- `zevpm build` is a wrapper that calls `zevic`. It collects all `.zev` files of `src/`, the files of `native/` and the dependencies, and passes them on.
- The executable is `build/<name>` (with `.exe` on Windows).
- With `kind = "lib"`, a static library and `include/<name>.h` are made in `build/`.

## zevfmt

`zevfmt` is the formatter. **It has no configuration file and no options**, and there is exactly one way of writing (the same idea as `gofmt`).

```
zevfmt file.zev          # the formatted result goes to standard output
zevfmt -w file.zev       # rewrite the file
zevfmt -check src/       # list the files that need formatting; exit code 1 if there are any
```

### Rules

| Item | Rule |
| --- | --- |
| Indentation | four spaces |
| Line length | lines are not wrapped (long lines stay as they are) |
| Braces | the opening brace is on the same line (`if (x) {`). `else` is on the same line as `}`. |
| Operators | one space on each side (`a + b`). No space for unary operators. |
| Commas | one space after. A comma after the last item of a multi-line list too. |
| Blank lines | consecutive blank lines become one. One blank line between functions. |
| `import` | sorted alphabetically |
| End of statement | no `;`. Trailing whitespace is removed, and the file ends with a newline. |
| Comments | the content is not changed. Only the position is aligned. |

- The meaning of the source does not change. The compiled result is the same whether it is formatted or not.
- A file with a syntax error is not formatted, and the error is shown.
- Formatting is **idempotent**. Formatting an already formatted result again changes nothing.
- `zevpm fmt` formats all the `.zev` files in the package.
- The implementation reuses the parser of the compiler (to keep comments, the parser keeps them).
- It is built in implementation stage 7. Until then, keep to these rules by hand.

## Tests

Tests are provided as a feature of the language. You write `test` blocks in the source and run them with `zevpm test`.

```
module MyApp.Util.Math
import Zevic.Test

fn Add(a: I32, b: I32) -> I32 { a + b }

test "Add adds two numbers" {
    Test.Equal(Add(1, 2), 3)
}

test "Add overflows" {
    Test.Panics(() => Add(2147483647, 1))
}
```

### How to write them

- Write `test "name" { ... }` at the top level of a file. The name is a string literal.
- They may be written inside the same module. Variables and functions, including private (lower-case) ones, are visible.
- Larger tests may be split into files ending in `_test.zev` (`Math_test.zev`). They are treated as the same module.
- `test` blocks and `_test.zev` files are **ignored in normal builds** and do not go into the executable.
- Files in the `tests/` directory are integration tests that use only public things.

### Zevic.Test

| Function | Meaning |
| --- | --- |
| `Test.Equal(actual, expected)` | they are equal (`T: Equatable`). When they differ, both values are shown. |
| `Test.NotEqual(a, b)` | they are not equal |
| `Test.True(cond)` / `Test.False(cond)` | truth values |
| `Test.Some(o)` / `Test.None(o)` | the state of an `Option` |
| `Test.Ok(r)` / `Test.Err(r)` | the state of a `Result` |
| `Test.Panics(f)` | `f` panics |
| `Test.Fail(msg)` | fail at once |

- Every assertion, when it fails, shows the file name and the line and aborts that test.

### Running

```
zevpm test                    # all
zevpm test Add                # only the tests whose name contains "Add"
```

- An executable for tests is built, and a runner that calls the tests in order goes into `main`.
- Each test is wrapped with `setjmp`. **Inside a test a Panic does not end the process**; it returns to the runner with `longjmp` and makes only that test fail.
- Things allocated on the heap inside a test may be carried over to the next test (leaks are not a concern).
- `defer` is not run in a test interrupted by a Panic.
- The display of the results:

```
running 3 tests
  ok    Add adds two numbers
  ok    Add overflows
  FAIL  Parse rejects empty input
        Math_test.zev:12: expected 1, got 0

2 passed, 1 failed
```

- If there are failures the exit code is `1`, otherwise `0`.
- Running tests in parallel, and benchmarks, are not included for now.

## Implementation plan

The first compiler, `zevic0`, is **written in C** and grown from small parts. In the future, the Zevic compiler is written in Zevic (self-hosting), and the C compiler becomes unnecessary.

### Stages

| Stage | Goal | What becomes possible |
| --- | --- | --- |
| 1 | Hello World | `module` / `fn` / strings / `Console.Println`. The parser, the skeleton of type checking, LLVM IR output and calling `clang` |
| 2 | Computation and control | integers and floating point, `let` and `mut`, `if`, `while`, `for` and `loop`, functions, overflow checks, Panic |
| 3 | Data | `struct`, `enum`, `match`, tuples, `Option`, `Result` and `?`, `Array`, `String` |
| 4 | Classes and C | `class`, `Init` and `New`, `interface`, `extern "C"` and `export "C"`, linking C files, `Map` |
| 5 | Abstractions | generics (constraints and monomorphization), closures, `defer`, `Iterable`, replacing with the Boehm GC |
| 6 | Tools | `zevpm` (`new`, `build`, `run`, `test` and `get`), `test` blocks, `zevic.toml`, the second batch of the standard library |
| 7 | Self-hosting | `zevfmt`, the compiler written in Zevic, bootstrapping |

- Making stage 1 work is the top priority. Until then, do not add features from the specification.
- At the end of each stage, put the samples and tests that work in that stage into the repository.
- `zevic0` does not free memory (no GC until stage 5). The compiler itself runs and ends quickly, so this is not a problem.

### The structure of zevic0 (C)

```
zevic0/
  lexer.c   parser.c   ast.c
  resolve.c        # module / import
  check.c          # type checking
  mono.c           # monomorphization
  lower.c          # closures, defer, ?
  emit_ll.c        # LLVM IR (text)
  driver.c         # calling clang
  runtime/         # zevic_alloc, strings, Array, Map, Panic
```

### Bootstrapping

1. Compile the compiler `zevic1`, written in Zevic, with `zevic0` (the one made in C).
2. Compile the same source with `zevic1` to make `zevic2`.
3. If the `.ll` files that `zevic1` and `zevic2` emit are **the same**, self-hosting has succeeded.
4. **Commit** the final `.ll` of this stage to the repository. Even without C, the compiler can be built with just `clang` right after cloning.

### Policy

- The implementation language is C (C11). The build is `clang` and a simple `Makefile`.
- The only dependency library is the bundled Boehm GC.
- At first, do not be greedy about error messages. File, line and cause are enough.
- Tests are basically golden tests: `.zev` files with the expected output next to them.

## Running the project

To grow the language over a long time, it is run as a GitHub organization. The name of the language is Zevic.

### GitHub organization

- The organization name is `zevic-lang` (`zevic` was already taken).
- It is created **private** at first, and made public at the stage where Hello World and the README work (v0.1.0).

| Repository | Content |
| --- | --- |
| `zevic` | the compiler (`zevic0`, later the self-hosted version) and the runtime |
| `zevpm` | the package manager (at first it may live in the same repository as `zevic`) |
| `stdlib` | the standard library (`Zevic.*`): `Zevic/<Module>/<Module>.zev`, and a `zevic.toml` |
| `docs` | the language specification, tutorials and design notes |
| `examples` | sample code |
| `.github` | Issue / PR templates and the code of conduct shared by the organization |

### License

- The compiler, the tools and the standard library: **Apache-2.0** (it has a patent clause, and can be used together with the bundled Boehm GC (MIT-style)).
- The specification and the documents: CC BY 4.0 (or likewise Apache-2.0).
- The README says that generated executables may need to show the license notice of the runtime.

### Branches and review

- `main` is always kept in a state where the build and the tests pass. Do not push directly; go through a PR.
- Changes to the language specification are discussed in a proposal in `docs` (`proposals/NNNN-title.md`) and then applied.
- Commit messages are in English, with a summary on the first line.

### CI (continuous integration)

- With GitHub Actions, build and test on three systems: Linux, macOS and Windows.
- Content: building `zevic0`, the golden tests in `tests/`, compiling the samples, and `zevfmt -check`.
- After self-hosting, it also checks that the `.ll` of the bootstrap matches.

## Open questions and future considerations

### Open questions

| Item | Status |
| --- | --- |
| Generic constraints | To be added in implementation stage 5. The policy is not to provide `where`. |
| A `Main` that returns a `Result` | Not allowed for now. To be reconsidered when needed. |

### Future considerations (not included now)

- A `NoGC` mode for ordinary programs (a kernel can be written with `--freestanding`, see "Freestanding programs"; this item is about using manual memory and the standard library together)
- `union`s and bit fields in `extern struct`
- Macros as a language feature (function arguments are of fixed length, and variable length is only `params` and `Printf`)
- Inheritance (the policy is not to add it; see whether composition and `interface` are enough while using the language)
- Incremental builds and compilation per module
- A package registry and version resolution
- A language server (LSP) and editor integration
- Direct use of C++ classes and templates
- Other LLVM targets such as WebAssembly
- Whether to let users write the `Never` type

## Appendix A: summary of the grammar (EBNF-like)

Notation: `A B` is concatenation, `A | B` is choice, `[A]` is optional, and `{A}` is repetition zero or more times. `'x'` is the character itself. A newline separates statements, and there is no `;`.

```
file        = 'module' modname { import } { decl }
import      = 'import' modname [ 'as' Ident ]
modname     = Ident { '.' Ident }

decl        = fnDecl | structDecl | classDecl | enumDecl | ifaceDecl
            | externBlock | exportFn | testDecl | constDecl
fnDecl      = [ 'mut' ] [ 'static' ] 'fn' Ident [ tparams ] '(' [ params ] ')' [ '->' type ] block
params      = param { ',' param } ; param = [ 'mut' ] Ident ':' type | 'params' Ident ':' type
tparams     = '<' tparam { ',' tparam } '>' ; tparam = Ident [ ':' type { '+' type } ]

classDecl   = 'class' Ident [ tparams ] [ ':' typelist ] '{' { field | fnDecl } '}'
structDecl  = 'struct' Ident [ tparams ] [ ':' typelist ] '{' { field | fnDecl } '}'
field       = ( 'let' | 'mut' | 'static' 'let' ) Ident ':' type [ '=' expr ]
enumDecl    = 'enum' Ident [ tparams ] [ ':' typelist ] '{' variant { ',' variant } [ ',' ] { fnDecl } '}'
variant     = Ident [ '(' typelist ')' | '{' field { ',' field } '}' ]
variantLit  = path '{' Ident ':' expr { ',' Ident ':' expr } [ ',' ] '}'      (the value of a named variant; path ends in an upper-case name, as in Shape.Named)
ifaceDecl   = 'interface' Ident [ tparams ] [ ':' typelist ] '{' { fnSig | fnDecl } '}'

externBlock = 'extern' '"C"' '{' { cfn | cstruct } '}'
cfn         = 'fn' Ident '(' [ cparams ] ')' [ '->' type ] ; cparams may end with ',' '...'
exportFn    = 'export' '"C"' fnDecl
testDecl    = 'test' String block

block       = '{' { stmt } [ expr ] '}'
stmt        = 'let' pat ':' type '=' expr | 'mut' pat ':' type '=' expr
            | expr [ assignOp expr ] | 'return' [ expr ] | jump
            | 'defer' expr | [ label ] loopStmt
loopStmt    = 'while' '(' expr ')' block | 'loop' block
            | 'for' '(' forPat 'in' expr ')' block
label       = ident '@'
jump        = ( 'break' | 'continue' ) [ '@' ident ]    (* no space before or after '@' *)
forPat      = pat | Ident ',' pat

expr        = ifExpr | matchExpr | asyncExpr | 'await' expr | binary | unary | postfix | lambda | literal | '(' expr ')'
asyncExpr   = 'async' block
ifExpr      = 'if' '(' expr ')' block [ 'else' ( ifExpr | block ) ]
matchExpr   = 'match' '(' expr ')' '{' arm { ',' arm } [ ',' ] '}'
arm         = pat [ 'if' '(' expr ')' ] '=>' expr
lambda      = '(' [ lparam { ',' lparam } ] ')' '=>' expr
postfix     = primary { '.' Ident | '(' [ args ] ')' | '[' expr ']' | '?' }

pat         = '_' | literal | Ident | range | tuplePat | variantPat | structPat
type        = Ident [ '<' typelist '>' ] | '(' typelist ')' | 'fn' '(' [ typelist ] ')' '->' type | '*' type
```

- The precedence of operators follows the table in the chapter "Variables, expressions and operators".
- The parentheses of conditions and the `{}` are mandatory (`if (x) { ... }`).
- Reserved words: `module import as fn let mut static struct class enum interface test extern export if else match while loop for in break continue return defer async await this params true false`

## Appendix B: a complete sample program

One program that uses the main features of the specification (it counts how often words occur). The arguments are `count <file>` or `top <file> [count]`.

```
module Main

import Zevic.Console
import Zevic.Env
import Zevic.Fs
import Zevic.Test
import Zevic.Text

enum Command {
    Count(String),
    Top(String, I64),
}

struct Entry {
    mut Word: String
    mut Count: I64

    fn Init(word: String, count: I64) {
        this.Word = word
        this.Count = count
    }
}

class Counter {
    mut counts: Map<String, I64> = Map.New()

    mut fn Add(word: String) {
        let n: I64 = this.counts.Get(word).UnwrapOr(0)
        this.counts.Set(word, n + 1)
    }

    fn Distinct() -> I64 { this.counts.Len() }

    // The `limit` most frequent words, the most frequent first (equal counts keep the order of the words).
    fn Top(limit: I64) -> Array<Entry> {
        mut items: Array<Entry> = []
        for ((w, n) in this.counts) {
            items.Push(Entry.New(w, n))
        }
        items.SortBy((a: Entry, b: Entry) => b.Count.Compare(a.Count))
        let end: I64 = if (limit < items.Len()) { limit } else { items.Len() }
        items.Slice(0, end)
    }
}

fn Parse(args: Array<String>) -> Result<Command, Error> {
    if (args.Len() < 2) {
        return Err(Error.New(ErrorKind.Invalid, "usage: wc <count|top> <file> [n]"))
    }
    match (args[0]) {
        "count" => Ok(Command.Count(args[1])),
        "top" => {
            let n: I64 = if (args.Len() > 2) { args[2].ToI64()? } else { 10 }
            Ok(Command.Top(args[1], n))
        },
        other => Err(Error.New(ErrorKind.Invalid, "unknown command: ${other}")),
    }
}

fn Load(path: String) -> Result<Counter, Error> {
    let text: String = Fs.ReadAll(path).Context("cannot read ${path}")?
    mut counter: Counter = Counter.New()
    for (line in Text.Lines(Text.ToLower(text))) {
        for (word in Text.Split(line, " ")) {
            if (!word.IsEmpty()) { counter.Add(word) }
        }
    }
    Ok(counter)
}

fn Run(args: Array<String>) -> Result<Unit, Error> {
    match (Parse(args)?) {
        Command.Count(path) => {
            let c: Counter = Load(path)?
            Console.Printf("%d distinct words\n", c.Distinct())
        },
        Command.Top(path, n) => {
            let c: Counter = Load(path)?
            for (i, e in c.Top(n)) {
                Console.Printf("%2d. %-12s %d\n", i + 1, e.Word, e.Count)
            }
        },
    }
    Ok(())
}

fn Main(args: Array<String>) {
    match (Run(args)) {
        Ok(_) => {},
        Err(e) => {
            Console.Eprintln(e.ToString())
            Env.Exit(1)
        },
    }
}

test "Parse rejects an unknown command" {
    Test.Err(Parse(["zzz", "a.txt"]))
}
```

- This sample is the same as `examples/apps/wordcount/src/Main.zev` and runs as it is with the compiler implementation (`tests/zevtest.c`, mode `examples`, checks that they match).
- The `Zevic` of the standard library can be omitted (`Console.Println` and `Zevic.Console.Println` are the same).
- The first goal of implementation stage 1 is not this program but "Hello World" (`module Main` / `Console.Println`).
