import * as vscode from "vscode";
import { VYX_KEYWORDS, VYX_TYPES } from "../types";

const BUILTIN_DOCS: Record<string, string> = {
    print: "Print a value to stdout, followed by a newline.",
    exit: "Terminate the program with the given exit code.",
    newArray: "Allocate a new array of the given size, filled with nil.",
    readFile: "Read the contents of a file as a string.",
    writeFile: "Write a string to a file.",
    readLine: "Read a line of input from stdin.",
    readInt: "Read an integer from stdin.",
    readDouble: "Read a double from stdin.",
    len: "Return the length of an array or string.",
    strLen: "Return the number of codepoints in a string.",
    strCharAt: "Return the codepoint at a given index.",
    strSubstr: "Return a substring of a string.",
    strContains: "Check whether a string contains a substring.",
    strIndexOf: "Return the index of the first occurrence of a substring.",
    strSplit: "Split a string on a separator.",
    dict: "Create a new dictionary.",
    dictGet: "Get a value from a dictionary by key.",
    dictHas: "Check whether a dictionary has a key.",
    dictLen: "Return the number of entries in a dictionary.",
    dictKeys: "Return the keys of a dictionary as an array.",
    map: "Apply a function to each element of an array.",
    filter: "Keep elements of an array that satisfy a predicate.",
    reduce: "Reduce an array to a single value.",
    every: "Return true when every element satisfies a predicate.",
    some: "Return true when at least one element satisfies a predicate."
};

const KEYWORD_DOCS: Record<string, string> = {
    let: "Declare a block-scoped variable.",
    const: "Declare an immutable block-scoped variable.",
    fn: "Declare a function or function expression.",
    import: "Import a module by path.",
    return: "Return from a function.",
    if: "Conditional branch.",
    else: "Alternative branch of an if.",
    while: "Repeat while a condition holds.",
    for: "Iterate with initialization, condition, and increment.",
    do: "Execute a block, then repeat while a condition holds.",
    enum: "Declare an enum type.",
    struct: "Declare a struct type.",
    try: "Begin an error-handling block.",
    catch: "Handle errors raised in a try block.",
    break: "Exit the enclosing loop.",
    continue: "Continue to the next iteration of the enclosing loop.",
    nil: "The nil value.",
    true: "The boolean true value.",
    false: "The boolean false value."
};

export class VyxHoverProvider implements vscode.HoverProvider {
    provideHover(
        document: vscode.TextDocument,
        position: vscode.Position,
        _token: vscode.CancellationToken
    ): vscode.ProviderResult<vscode.Hover> {
        const word = document.getWordRangeAtPosition(position);
        if (!word) return undefined;
        const text = document.getText(word);
        const doc = BUILTIN_DOCS[text] ?? KEYWORD_DOCS[text];
        if (!doc) return undefined;
        return new vscode.Hover(doc, word);
    }
}