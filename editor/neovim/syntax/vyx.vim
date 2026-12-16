" Vyx syntax highlighting
" Maintainer: Vyx project

if exists("b:current_syntax")
    finish
endif

syn case match

syn keyword vyxKeyword let fn import return if else while for do enum struct try catch break continue var loop switch match type async await yield throw nil
syn keyword vyxConstant true false null
syn keyword vyxType i32 i64 f32 f64 bool string array dict void auto
syn keyword vyxBuiltin print exit newArray readFile writeFile readLine readInt readDouble len strLen strCharAt strSubstr strContains strIndexOf strSplit dict dictGet dictHas dictLen dictKeys map filter reduce

syn region vyxComment start="//" end="$"
syn region vyxComment start="/\\*" end="\\*/" contains=@NoSpell
syn region vyxString start=+"+ end=+"+ skip=+\\\\"+\\\|\\"+ contains=vyxEscape
syn region vyxChar start=+'+ end=+'+ skip=+\\\\'+\\\|\\'+

syn match vyxEscape "\\\\([nrt\\\\\"'])"
syn match vyxNumber "\\<\\d\\+\\.\\d\\+\\>" contains=vyxFloat
syn match vyxNumber "\\<\\d\\+\\>"
syn region vyxFloat start="\\." end="$" contains=vyxNumber

syn match vyxOperator "===\|==\|!=\|<=\|>=\|&&\||||\|\+\|-\|\*\|/\|%\|!\|<\|>\|+=\|-=\|\*=\|/=\|%=\|="
syn match vyxPunctuation "(\|)\|{\|}\|\[\]\|\.\|,\|:"

syn match vyxIdentifier "[a-zA-Z_][a-zA-Z0-9_]*"

hi def link vyxComment Comment
hi def link vyxString String
hi def link vyxEscape SpecialChar
hi def link vyxNumber Number
hi def link vyxFloat Float
hi def link vyxKeyword Keyword
hi def link vyxConstant Constant
hi def link vyxType Type
hi def link vyxBuiltin Function
hi def link vyxOperator Operator
hi def link vyxPunctuation Delimiter
hi def link vyxIdentifier Identifier

let b:current_syntax = "vyx"
