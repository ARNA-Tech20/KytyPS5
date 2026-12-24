#!/bin/bash
# usage: run.sh <shader_recompiler_compute_tests> instructions|waves [seed]
# Generates programs, runs them and compares the results with the Python reference.
set -e
here=$(dirname "$(realpath "$0")"); tests=$(realpath "$1"); kind=$2; seed=${3:-1}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
python3 "$here/$kind.py" "$seed"
: > out.txt; first=0; count=$(wc -l < progs.txt)
while [ "$first" -lt "$count" ]; do
  # A program that the recompiler refuses ends the process: note it and go on after it.
  "$tests" --programs progs.txt "$first" > part.txt 2> part.err || true
  cat part.txt >> out.txt
  last=$(grep -a '^RUN' part.txt | tail -1 | awk '{print $2}')
  [ -n "$last" ] || { cat part.err; exit 1; }
  if [ "$(tail -1 part.txt | cut -c1-3)" = RUN ]; then
    echo "BAD $(tail -c 250 part.err | tr '\n' ' ')" >> out.txt
  fi
  first=$((last + 1))
done
python3 "$here/check_$kind.py"
