#!/bin/sh
# Doxygen input filter for the OFX headers.
#
# A property's @propdef block becomes "Type", "Dimension" and "Default"
# bullets in the API reference. Its other keys, and @actiondef blocks, are
# omitted. (gen-props.py parses the same blocks for the generated headers and the
# property reference.)
#
# The indent of a bullet matters. Markdown treats a line as code if it is indented
# 4 spaces more than the paragraph before it, and doxygen rejects a list item that
# is indented less than the list before it. So this gives these bullets, and those
# in the comment such as "- Valid Values -", the indent of the list before them in
# the comment, or no indent if there is no list.
#
# Each line becomes one line, so doxygen's line numbers still match the header.
exec awk '
function spaces(n,    s) { s = ""; while (n-- > 0) s = s " "; return s }
function margin() { return list >= 0 ? list : 0 }
function indentOf(line) { match(line, /^[ \t]*/); return RLENGTH }
function bullet(label, text) { return spaces(margin()) "- " label " - " text }
function constant(v) { return v ~ /^Ofx[A-Za-z0-9]+$/ ? "::k" v : v }
function value(v,    n, parts, i, out) {
  gsub(/^\[|\]$/, "", v)
  n = split(v, parts, /, */)
  for (i = 1; i <= n; i++)
    out = out (i > 1 ? ", " : "") constant(parts[i])
  return out
}
block == "" && /@propdef/ { block = "propdef"; shift = 0; print ""; next }
block == "" && /@actiondef/ { block = "actiondef"; shift = 0; print ""; next }
block != "" && /\*\// { block = ""; print; next }
block == "propdef" && /^[ \t]*type:/ {
  t = $0
  sub(/^[ \t]*type:[ \t]*/, "", t)
  if (t == "valueType") t = "the parameter'"'"'s value type"
  else if (t == "bool") t = "int, 0 or 1"
  else if (t == "enum") t = "string"
  print bullet("Type", t)
  next
}
block == "propdef" && /^[ \t]*dimension:/ {
  d = $0
  sub(/^[ \t]*dimension:[ \t]*/, "", d)
  if (d == "N" || d == "0") d = "any number"
  else if (d == "valueStruct") d = "one for each of the parameter'"'"'s values"
  print bullet("Dimension", d)
  next
}
block == "propdef" && /^[ \t]*default:/ {
  v = $0
  sub(/^[ \t]*default:[ \t]*/, "", v)
  print bullet("Default", value(v))
  next
}
block != "" { print ""; next }
/\/\*\*/ { list = -1; shift = 0 }
/^[ \t]*- (Valid Values|Default|Type|Dimension|Property Set)( -|$)/ {
  shift = indentOf($0) - margin()
  if (list < 0) list = margin()
  print spaces(margin()) substr($0, indentOf($0) + 1)
  next
}
shift > 0 {
  if ($0 !~ /^[ \t]*$/ && indentOf($0) > shift) { print substr($0, shift + 1); next }
  shift = 0
}
/^[ \t]*- / { if (list < 0 || indentOf($0) < list) list = indentOf($0) }
$0 !~ /^[ \t]*($|- )/ && list >= 0 && indentOf($0) <= list { list = -1 }
{ print }
' "$1"
