#include "test_harness.hpp"

#include "koda/chunk.hpp"
#include "koda/engine.hpp"
#include "koda/function.hpp"
#include "koda/value.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <unistd.h>

TEST_CASE("phase15_5: FormatValue handles named, anonymous, and script closures")
{
    {
        auto out = test::RunSource("fn f() {}\nprint(f)\n");
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("<fn: f>\n"));
    }

    {
        auto out = test::RunSource(
            "let x = 1\n"
            "let g = fn() { return x }\n"
            "print(g)\n"
            "print(str(g))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("<fn: <anon>>\n<fn: <anon>>\n"));
    }

    {
        auto scriptClosure =
            MakeObject<Closure>(std::make_shared<Function>(""));
        CHECK_EQ(FormatValue(scriptClosure), Str("<script>"));

        auto nullClosure = MakeObject<Closure>(nullptr);
        CHECK_EQ(FormatValue(nullClosure), Str("<script>"));

        auto namedClosure =
            MakeObject<Closure>(std::make_shared<Function>("foo"));
        CHECK_EQ(FormatValue(namedClosure), Str("<fn: foo>"));

        auto rawFn = MakeObject<Function>("bar");
        CHECK_EQ(FormatValue(rawFn), Str("<fn: bar>"));
    }

    {
        SourceFile source("<test>", "let x = 1 + 2\nprint(x)\n");
        DiagnosticEngine diagnostics{};
        Lexer lexer(source, diagnostics);
        auto tokens = lexer.Tokenize();
        CHECK(!diagnostics.HasErrors());

        Compiler compiler(diagnostics);
        auto script = compiler.Compile(tokens, false);
        CHECK(script != nullptr);
        CHECK(!diagnostics.HasErrors());

        int pipeFd[2];
        CHECK(pipe(pipeFd) == 0);

        std::fflush(stdout);
        int savedStdout = dup(STDOUT_FILENO);
        dup2(pipeFd[1], STDOUT_FILENO);
        close(pipeFd[1]);

        VM vm(diagnostics);
        vm.SetTrace(true);
        auto result = vm.Interpret(script);

        std::fflush(stdout);
        dup2(savedStdout, STDOUT_FILENO);
        close(savedStdout);

        Str captured{};
        char buf[4096];
        ssize_t n = 0;
        while ((n = read(pipeFd[0], buf, sizeof(buf))) > 0)
        {
            captured.append(buf, static_cast<usize>(n));
        }
        close(pipeFd[0]);

        CHECK(result == InterpretResult::Ok);
        CHECK(captured.find("<script>") != Str::npos);
        CHECK(captured.find("\n3\n") != Str::npos);
    }
}

TEST_CASE(
    "phase15_5: cycle detection in FormatValue, flatten, and json.stringify"
)
{
    {
        auto out = test::RunSource("let a = []\npush(a, a)\nprint(a)\n");
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("[[...]]\n"));
    }

    {
        auto out =
            test::RunSource("let m = {}\nm[\"self\"] = m\nprint(m)\n");
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("{self: {...}}\n"));
    }

    {
        auto out = test::RunSource(
            "struct Node { next }\n"
            "let n = Node(nil)\n"
            "n.next = n\n"
            "print(n)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("Node{ next: Node { ... } }\n"));
    }

    {
        auto out = test::RunSource(
            "let x = [1, 2]\n"
            "print([x, x])\n"
            "print(flatten([x, x]))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("[[1, 2], [1, 2]]\n[1, 2, 1, 2]\n"));
    }

    {
        auto out = test::RunSource(
            "let a = [1]\n"
            "push(a, a)\n"
            "let r = catch flatten(a)\n"
            "print(r.ok, r.error)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false Cannot flatten a cyclic list\n"));
    }

    {
        auto out = test::RunSource(
            "let a = []\n"
            "let b = [a]\n"
            "push(a, b)\n"
            "let r = catch flatten(a)\n"
            "print(r.ok)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\n"));
    }

    {
        auto out = test::RunSource("let a = []\npush(a, a)\nflatten(a)\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("Cannot flatten a cyclic list"));
    }

    {
        auto out = test::RunSource(
            "import \"json\"\n"
            "let a = []\n"
            "push(a, a)\n"
            "let m = {}\n"
            "m[a] = 1\n"
            "print(json.stringify(m))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("{\"[[...]]\":1}\n"));
    }

    {
        auto out = test::RunSource(
            "import \"json\"\n"
            "let m = {}\n"
            "m[m] = 1\n"
            "print(json.stringify(m))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK(out.output.find("{...}") != Str::npos);
        CHECK(out.output.find(":1") != Str::npos);
    }
}

TEST_CASE("phase15_5: mutation during iteration guards")
{
    {
        auto out = test::RunSource(
            "let a = [1, 2, 3, 4]\n"
            "let r = catch map(a, fn(x) { pop(a); return x })\n"
            "print(r.ok, r.error)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false List modified during iteration\n"));
    }

    {
        auto out = test::RunSource(
            "let a = [1, 2, 3, 4, 5, 6, 7, 8]\n"
            "let r = map(a, fn(x) { pop(a); return x })\n"
            "print(r)\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("List modified during iteration"));
    }

    {
        auto out = test::RunSource(
            "let a = [1, 2, 3, 4]\n"
            "let r1 = catch where(a, fn(x) { pop(a); return true })\n"
            "let b = [1, 2, 3, 4]\n"
            "let r2 = catch reduce(b, 0, fn(acc, x) { pop(b); return acc + x })\n"
            "let c = [1, 2, 3, 4]\n"
            "let r3 = catch any(c, fn(x) { pop(c); return false })\n"
            "let d = [1, 2, 3, 4]\n"
            "let r4 = catch all(d, fn(x) { pop(d); return true })\n"
            "print(r1.ok, r1.error)\n"
            "print(r2.ok, r2.error)\n"
            "print(r3.ok, r3.error)\n"
            "print(r4.ok, r4.error)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(
            out.output,
            Str("false List modified during iteration\n"
                "false List modified during iteration\n"
                "false List modified during iteration\n"
                "false List modified during iteration\n")
        );
    }

    {
        auto out = test::RunSource(
            "let a = [1, 2, 3]\n"
            "print(map(a, fn(x) { push(a, x * 10); return x }))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("[1, 2, 3]\n"));
    }

    {
        auto out = test::RunSource(
            "let a = [1, 2, 3, 4]\n"
            "fn run() {\n"
            "    for (let i, x in a) {\n"
            "        pop(a)\n"
            "    }\n"
            "}\n"
            "let r = catch run()\n"
            "print(r.ok, r.error)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false List modified during iteration\n"));
    }

    {
        auto out = test::RunSource(
            "let a = [1, 2, 3, 4, 5, 6, 7, 8]\n"
            "for (let i, x in a) {\n"
            "    pop(a)\n"
            "}\n"
            "print(\"completed\")\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("List modified during iteration"));
    }

    {
        auto out = test::RunSource(
            "for (let i, x in [10, 20]) {\n"
            "    print(i, x)\n"
            "}\n"
            "for (let k, v in {\"a\": 1}) {\n"
            "    print(k, v)\n"
            "}\n"
            "for (let i, ch in \"hi\") {\n"
            "    print(i, ch)\n"
            "}\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("0 10\n1 20\na 1\n0 h\n1 i\n"));
    }
}

TEST_CASE(
    "phase15_5: open-upvalue and frame unwinding across catch, CallValue, and "
    "ffi"
)
{
    {
        auto out = test::RunSource(
            "let leaked = nil\n"
            "fn boom(x) {\n"
            "    let a = \"hello_upvalue\"\n"
            "    leaked = fn() => a\n"
            "    return 1 / 0\n"
            "}\n"
            "let r = catch reduce([boom], [1], map)\n"
            "print(r.ok, leaked())\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false hello_upvalue\n"));
    }

    {
        SourceFile source(
            "<test>",
            "let leaked = nil\n"
            "fn boom() {\n"
            "    let a = \"hello_upvalue\"\n"
            "    leaked = fn() => a\n"
            "    return 1 / 0\n"
            "}\n"
            "boom()\n"
        );
        DiagnosticEngine diagnostics{};
        Lexer lexer(source, diagnostics);
        auto tokens = lexer.Tokenize();
        CHECK(!diagnostics.HasErrors());

        Compiler compiler(diagnostics);
        auto script = compiler.Compile(tokens, false);
        CHECK(script != nullptr);
        CHECK(!diagnostics.HasErrors());

        VM vm(diagnostics);
        auto result = vm.Interpret(script);
        CHECK(result == InterpretResult::RuntimeError);

        auto leaked = vm.FindGlobal("leaked");
        CHECK(leaked.has_value());
        CHECK(IsClosure(*leaked));
        auto callRes = vm.CallValue(*leaked, {});
        CHECK(callRes.has_value());
        CHECK(IsString(*callRes));
        CHECK_EQ(AsString(*callRes), Str("hello_upvalue"));
    }

    {
        auto out = test::RunSource("let r = map([1, 2], slice)\nprint(r)\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining(
            "'slice' expects 3 arguments but got 1"
        ));
    }

    {
        auto out = test::RunSource(
            "import \"math\"\n"
            "let r = map([1, 2], math.pow)\n"
            "print(r)\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining(
            "'pow' expects 2 arguments but got 1"
        ));
    }

    {
        auto out = test::RunSource(
            "import \"math\"\n"
            "for (let i in 0..50) {\n"
            "    let r = catch map([1, 2], math.pow)\n"
            "    if (r.ok) {\n"
            "        assert(false, \"should fail\")\n"
            "    }\n"
            "}\n"
            "print(\"loop ok\")\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("loop ok\n"));
    }

    {
        auto out = test::RunSource(
            "import \"ffi\"\n"
            "import \"buffer\"\n"
            "import \"os\"\n"
            "let libc_path = os.platform == \"macos\" ? \"libSystem.B.dylib\" : "
            "(os.platform == \"windows\" ? \"ucrtbase.dll\" : \"libc.so.6\")\n"
            "let libc = ffi.open(libc_path)\n"
            "let qsort_fn = ffi.bind(ffi.lookup(libc, \"qsort\"), \"void\", "
            "[\"ptr\", \"u64\", \"u64\", \"ptr\"])\n"
            "let abs_fn = ffi.bind(ffi.lookup(libc, \"abs\"), \"i32\", "
            "[\"i32\"])\n"
            "let nums = buffer.alloc(16)\n"
            "buffer.write_i32(nums, 0, 3)\n"
            "buffer.write_i32(nums, 4, 1)\n"
            "buffer.write_i32(nums, 8, 2)\n"
            "buffer.write_i32(nums, 12, 4)\n"
            "let cmp = ffi.callback(\"i32\", [\"ptr\", \"ptr\"], fn(a, b) {\n"
            "    assert(false, \"boom_in_callback\")\n"
            "    return 0\n"
            "})\n"
            "let r = catch qsort_fn(nums, 4, 4, cmp)\n"
            "print(r.ok, r.error, abs_fn(-42))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false boom_in_callback 42\n"));
    }
}

TEST_CASE("phase15_5: Chunk constant overflow and safe allocation caps")
{
    {
        Chunk chunk{};
        auto s1 = chunk.AddConstant(MakeObject<String>("hello"));
        auto s2 = chunk.AddConstant(MakeObject<String>("hello"));
        CHECK(s1.has_value());
        CHECK(s2.has_value());
        CHECK_EQ(*s1, *s2);

        auto nPosZero = chunk.AddConstant(0.0);
        auto nPosZero2 = chunk.AddConstant(0.0);
        auto nNegZero = chunk.AddConstant(-0.0);
        CHECK(nPosZero.has_value());
        CHECK(nPosZero2.has_value());
        CHECK(nNegZero.has_value());
        CHECK_EQ(*nPosZero, *nPosZero2);
        CHECK(*nNegZero != *nPosZero);

        auto b1 = chunk.AddConstant(true);
        auto b2 = chunk.AddConstant(true);
        auto nil1 = chunk.AddConstant(std::monostate{});
        auto nil2 = chunk.AddConstant(std::monostate{});
        CHECK(b1.has_value() && b2.has_value() && *b1 == *b2);
        CHECK(nil1.has_value() && nil2.has_value() && *nil1 == *nil2);
    }

    {
        Chunk chunk{};
        for (u32 i = 0; i <= std::numeric_limits<u16>::max(); ++i)
        {
            auto idx = chunk.AddConstant(static_cast<f64>(i));
            CHECK(idx.has_value());
            CHECK_EQ(*idx, static_cast<u16>(i));
        }
        CHECK(!chunk.AddConstant(65536.0).has_value());
    }

    {
        Str src{};
        src.reserve(32770 * 18);
        for (usize i = 0; i < 32770; ++i)
        {
            src.append(fmt::format("let x{} = {}\n", i, i));
        }
        auto out = test::RunSource(src);
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining("Too many constants in one chunk"));
    }

    {
        auto out = test::RunSource(
            "import \"buffer\"\n"
            "let r = catch buffer.alloc(1000000000000)\n"
            "print(r.ok)\n"
            "print(contains(r.error, \"out of memory\"))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\ntrue\n"));
    }

    {
        auto out = test::RunSource(
            "import \"json\"\n"
            "let r = catch json.stringify([1], true, 1000000000000)\n"
            "print(r.ok)\n"
            "print(contains(r.error, \"indent\"))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\ntrue\n"));
    }

    {
        auto out = test::RunSource(
            "import \"ffi\"\n"
            "let r = catch ffi.array_type(\"i32\", 1000000000000)\n"
            "print(r.ok)\n"
            "print(ffi.sizeof(ffi.array_type(\"i32\", 10000)))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\n40000\n"));
    }

    {
        auto tmpPath =
            std::filesystem::temp_directory_path() / "koda_test_15_5_read.bin";
        {
            std::ofstream ofs(tmpPath, std::ios::binary);
            ofs << "abc";
        }
        auto out = test::RunSource(fmt::format(
            "import \"io\"\n"
            "let f = io.open(\"{}\", \"r\")\n"
            "let r = catch io.read_bytes(f, 1000000000000)\n"
            "io.close(f)\n"
            "print(r.ok)\n"
            "print(contains(r.error, \"out of memory\"))\n",
            tmpPath.generic_string()
        ));
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\ntrue\n"));
    }
}

TEST_CASE(
    "phase15_5: directory import, Engine::RunFile, and fs.list_dir safety"
)
{
    auto tmpDir =
        std::filesystem::temp_directory_path() / "koda_test_15_5_dir.koda";
    std::error_code ec;
    std::filesystem::create_directories(tmpDir, ec);
    CHECK(!ec);

    auto importSpec =
        (std::filesystem::temp_directory_path() / "koda_test_15_5_dir")
            .generic_string();

    {
        auto out = test::RunSource(fmt::format(
            "let r = catch (fn() {{ import \"{}\" }})()\n"
            "print(r.ok)\n"
            "print(contains(r.error, \"Cannot import directory\"))\n",
            importSpec
        ));
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\ntrue\n"));
    }

    {
        auto out = test::RunSource(fmt::format("import \"{}\"\n", importSpec));
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("Cannot import directory"));
    }

    {
        Engine engine;
        auto res = engine.RunFile(tmpDir);
        CHECK(res == InterpretResult::CompileError);
        CHECK(
            engine.FormatDiagnostics().find("Cannot run directory") != Str::npos
        );
    }

    {
        {
            std::ofstream ofs(tmpDir / "sample.txt", std::ios::binary);
            ofs << "hi";
        }
        auto out = test::RunSource(fmt::format(
            "import \"fs\"\n"
            "let entries = fs.list_dir(\"{0}\")\n"
            "print(contains(join(entries, \",\"), \"sample.txt\"))\n"
            "let r = catch fs.list_dir(\"{0}/does_not_exist_xyz\")\n"
            "print(r.ok)\n",
            tmpDir.generic_string()
        ));
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("true\nfalse\n"));
    }

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("phase15_6: Compiler::Variable local metadata lookup")
{
    {
        auto out = test::RunSource(
            "let f = fn(x, y, z) => z\n"
            "let res = f(1, 2, match (0) {\n"
            "    0 => {\n"
            "        let a = 1\n"
            "        a = 2\n"
            "        a\n"
            "    }\n"
            "})\n"
            "print(res)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("2\n"));
    }

    {
        auto out = test::RunSource(
            "{\n"
            "    const x = match (0) {\n"
            "        0 => {\n"
            "            let y = 1\n"
            "            y = 2\n"
            "            y += 3\n"
            "            y\n"
            "        }\n"
            "    }\n"
            "    print(x)\n"
            "}\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("5\n"));
    }

    {
        auto out = test::RunSource(
            "{\n"
            "    let x = match (0) {\n"
            "        0 => {\n"
            "            let a = 1\n"
            "            const b = 2\n"
            "            b = 3\n"
            "            b\n"
            "        }\n"
            "    }\n"
            "}\n"
        );
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'b'"
        ));
    }

    {
        auto out = test::RunSource(
            "{\n"
            "    let x = match (0) {\n"
            "        0 => {\n"
            "            let a = 1\n"
            "            const b = 2\n"
            "            b += 1\n"
            "            b\n"
            "        }\n"
            "    }\n"
            "}\n"
        );
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'b'"
        ));
    }

    {
        auto out = test::RunSource(
            "{\n"
            "    const x = match (0) {\n"
            "        0 => {\n"
            "            let y = 10\n"
            "            let inc = fn() {\n"
            "                y += 1\n"
            "                return y\n"
            "            }\n"
            "            inc()\n"
            "            inc()\n"
            "        }\n"
            "    }\n"
            "    print(x)\n"
            "}\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("12\n"));
    }

    {
        auto out = test::RunSource(
            "{\n"
            "    let x = match (0) {\n"
            "        0 => {\n"
            "            let a = 1\n"
            "            const b = 2\n"
            "            let bad = fn() {\n"
            "                b = 3\n"
            "            }\n"
            "            bad()\n"
            "        }\n"
            "    }\n"
            "}\n"
        );
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'b'"
        ));
    }
}

TEST_CASE("phase15_6: break and continue unwinding in match and catch")
{
    {
        auto out = test::RunSource(
            "let seen = []\n"
            "for (let i in 0..5) {\n"
            "    let x = match (i) {\n"
            "        2 => { continue }\n"
            "        _ => i\n"
            "    }\n"
            "    push(seen, x)\n"
            "}\n"
            "print(seen)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("[0, 1, 3, 4]\n"));
    }

    {
        auto out = test::RunSource(
            "let seen = []\n"
            "for (let i in 0..5) {\n"
            "    let x = match (i) {\n"
            "        3 => { break }\n"
            "        _ => i\n"
            "    }\n"
            "    push(seen, x)\n"
            "}\n"
            "print(seen)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("[0, 1, 2]\n"));
    }

    {
        auto out = test::RunSource(
            "let fns = []\n"
            "let sum = 0\n"
            "for (let i in 0..4) {\n"
            "    let v = 10 + match (i) {\n"
            "        2 => {\n"
            "            let c = i * 10\n"
            "            push(fns, fn() => c)\n"
            "            continue\n"
            "        }\n"
            "        _ => i\n"
            "    }\n"
            "    sum += v\n"
            "}\n"
            "let f = fn(a, b, c) => a + b + c\n"
            "let res = 0\n"
            "for (let i in 0..4) {\n"
            "    res = f(1, 2, match (i) {\n"
            "        2 => { break }\n"
            "        _ => i\n"
            "    })\n"
            "}\n"
            "print(sum, fns[0](), res)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("34 20 4\n"));
    }

    {
        auto out = test::RunSource(
            "for (let i in 0..3) {\n"
            "    let r = catch match (i) {\n"
            "        1 => { break }\n"
            "        _ => 10\n"
            "    }\n"
            "}\n"
            "let z = 1 / 0\n"
            "print(\"after:\", z)\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("Division by zero"));
        CHECK_EQ(out.output, Str(""));
    }

    {
        auto out = test::RunSource(
            "for (let i in 0..3) {\n"
            "    let r = catch (catch match (i) {\n"
            "        1 => { continue }\n"
            "        _ => i\n"
            "    })\n"
            "}\n"
            "let z = 1 / 0\n"
            "print(\"after:\", z)\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining("Division by zero"));
        CHECK_EQ(out.output, Str(""));
    }

    {
        auto out = test::RunSource(
            "let r = catch match (0) {\n"
            "    0 => {\n"
            "        for (let i in 0..5) {\n"
            "            if (i == 2) {\n"
            "                break\n"
            "            }\n"
            "        }\n"
            "        1 / 0\n"
            "    }\n"
            "}\n"
            "print(r.ok)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false\n"));
    }
}

TEST_CASE("phase15_6: empty-message errors and m_errorReported")
{
    {
        auto out = test::RunSource(
            "let r = catch assert(false, \"\")\n"
            "print(r.ok, len(r.error))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false 0\n"));
    }

    {
        auto out = test::RunSource("assert(false, \"\")\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK_EQ(out.diagnostics.size(), static_cast<usize>(1));
    }

    {
        auto out = test::RunSource(
            "let r = catch map([1], fn(x) { assert(false, \"\") })\n"
            "print(r.ok, len(r.error))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false 0\n"));
    }

    {
        auto out = test::RunSource("map([1], fn(x) { 1 / 0 })\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK_EQ(out.diagnostics.size(), static_cast<usize>(1));
        CHECK(out.HasDiagnosticContaining("Division by zero"));
    }

    {
        auto out = test::RunSource(
            "map([1], fn(x) { map([2], fn(y) { 1 / 0 }) })\n"
        );
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK_EQ(out.diagnostics.size(), static_cast<usize>(1));
        CHECK(out.HasDiagnosticContaining("Division by zero"));
    }

    {
        auto tmpFile =
            std::filesystem::temp_directory_path() / "koda_test_15_6_empty.koda";
        {
            std::ofstream ofs(tmpFile, std::ios::binary);
            ofs << "assert(false, \"\")\n";
        }
        auto out = test::RunSource(fmt::format(
            "let r = catch (fn() {{ import \"{}\" }})()\n"
            "print(r.ok, len(r.error))\n",
            tmpFile.generic_string()
        ));
        std::error_code ec;
        std::filesystem::remove(tmpFile, ec);
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false 0\n"));
    }

    {
        Engine engine;
        auto evalRes = engine.Eval(
            "fn boom() { return 1 / 0 }\n"
            "fn check() { let r = catch assert(false, \"\"); return r.ok }\n"
        );
        CHECK(evalRes == InterpretResult::Ok);

        auto boomRes = engine.Call("boom");
        CHECK(!boomRes.has_value());

        auto checkRes = engine.Call("check");
        CHECK(checkRes.has_value());
        CHECK(IsBool(*checkRes));
        CHECK_EQ(AsBool(*checkRes), false);
    }
}

TEST_CASE("phase15_6: const enforcement for forward globals and builtins")
{
    {
        auto out = test::RunSource("print = 42\nprint(\"hi\")\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'print'"
        ));
    }

    {
        auto out = test::RunSource("len = 1\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'len'"
        ));
    }

    {
        auto out = test::RunSource("Result = 0\n");
        CHECK(out.result == InterpretResult::RuntimeError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'Result'"
        ));
    }

    {
        Engine engine;
        CHECK(engine.Eval("fn sneak() { X += 1 }") == InterpretResult::Ok);
        CHECK(engine.Eval("const X = 1") == InterpretResult::Ok);
        CHECK(engine.Eval("sneak()") == InterpretResult::RuntimeError);
        CHECK(
            engine.FormatDiagnostics().find(
                "Cannot assign to const variable 'X'"
            ) != Str::npos
        );
    }

    {
        auto out = test::RunSource(
            "let r = catch (fn() { print = 42 })()\n"
            "print(r.ok, contains(r.error, \"Cannot assign to const "
            "variable\"))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("false true\n"));
    }

    {
        auto out = test::RunSource("fn sneak() { X = 99 }\nconst X = 1\n");
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'X'"
        ));
    }

    {
        auto out = test::RunSource("fn sneak() { X += 1 }\nconst X = 1\n");
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'X'"
        ));
    }

    {
        auto out = test::RunSource("fn sneak() { foo = 1 }\nfn foo() {}\n");
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'foo'"
        ));
    }

    {
        auto out = test::RunSource("fn sneak() { P = 1 }\nstruct P { x }\n");
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'P'"
        ));
    }

    {
        auto out = test::RunSource("fn sneak() { math = 1 }\nimport \"math\"\n");
        CHECK(out.compileError);
        CHECK(out.HasDiagnosticContaining(
            "Cannot assign to const variable 'math'"
        ));
    }

    {
        auto out = test::RunSource(
            "fn get_pi() { return PI }\n"
            "const PI = 3.14\n"
            "print(get_pi())\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("3.14\n"));
    }

    {
        auto out = test::RunSource(
            "fn is_even(n) { return n == 0 ? true : is_odd(n - 1) }\n"
            "fn is_odd(n) { return n == 0 ? false : is_even(n - 1) }\n"
            "print(is_even(4), is_odd(3))\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("true true\n"));
    }

    {
        auto out = test::RunSource(
            "fn bump() { X += 1 }\n"
            "let X = 1\n"
            "bump()\n"
            "print(X)\n"
        );
        CHECK(out.result == InterpretResult::Ok);
        CHECK_EQ(out.output, Str("2\n"));
    }

    {
        Engine engine;
        CHECK(engine.Eval("fn sneak() { X = 99 }") == InterpretResult::Ok);
        CHECK(engine.Eval("const X = 1") == InterpretResult::Ok);
        CHECK(engine.Eval("sneak()") == InterpretResult::RuntimeError);
        CHECK(
            engine.FormatDiagnostics().find(
                "Cannot assign to const variable 'X'"
            ) != Str::npos
        );
    }

    {
        Engine engine;
        engine.SetGlobal("score", 10.0);
        CHECK(engine.Eval("score = score + 5") == InterpretResult::Ok);
        auto score = engine.GetGlobal("score");
        CHECK(score.has_value());
        CHECK(IsNumber(*score));
        CHECK_EQ(AsNumber(*score), 15.0);
    }
}
