#!/bin/sh
# The AROS linker stamps the ABI on linked files, not on individual objects.
set -eu
export LC_ALL=C
expected=$1
shift

if [ "$#" -eq 0 ]; then
	tmp=$(mktemp -d)
	trap 'rm -rf "$tmp"' EXIT
	printf 'int main(void) { return 0; }\n' | x86_64-aros-gcc -x c - -o "$tmp/probe"
	set -- "$tmp/probe"
fi

for binary do
	actual=$(x86_64-aros-readelf -h "$binary" | awk '
		/Class:.*ELF64/ { elf64 = 1 }
		/OS\/ABI:.*AROS/ { aros = 1 }
		/ABI Version:/ { abi = $NF }
		/Machine:.*X86-64/ { x86 = 1 }
		END { if (elf64 && aros && x86) print abi }
	')
	if [ "$actual" != "$expected" ]; then
		echo "$binary: expected AROS x86_64 ABIv$expected, found ABI ${actual:-unknown}. Check the toolchain and rebuild with cleanall." >&2
		exit 1
	fi
done
