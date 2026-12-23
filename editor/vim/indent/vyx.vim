" Vyx indent
setlocal indentexpr=VyxIndent()
setlocal indentkeys=0{,0},0),0],:,!^F,o,O,e

function! VyxIndent()
  let l:prev = prevnonblank(v:lnum - 1)
  if l:prev == 0
    return 0
  endif
  let l:ind = indent(l:prev)
  let l:line = getline(l:prev)
  if l:line =~ '{\s*$'
    let l:ind += &shiftwidth
  endif
  let l:cur = getline(v:lnum)
  if l:cur =~ '^\s*}'
    let l:ind -= &shiftwidth
  endif
  return l:ind
endfunction