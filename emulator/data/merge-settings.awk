# Print the phone's shell.ini with the emulator's values in it, comments kept.
#   awk -f merge-settings.awk emulator-shell.ini phone-shell.ini
# A key that the phone's file does not have (any more) is added to its section, and named on
# stderr: it was probably renamed there, and the emulator's value has no effect.
function flush_section(    i) {
	for (i = 1; i <= count; i++)
		if (where[i] == section && !(i in used)) {
			print line[i]
			used[i] = 1
			print "bananui-emu: " section " " name[i] ": not in the phone's settings" > "/dev/stderr"
		}
}
{
	key = $0
	sub(/[[:space:]]*=.*/, "", key)
	known = /^[A-Za-z]/ && index($0, "=")
}
/^\[/ {
	if (NR != FNR) flush_section()
	section = $0
}
NR == FNR {
	if (known) {
		where[++count] = section
		name[count] = key
		line[count] = $0
	}
	next
}
FNR == 1 && !/^\[/ { section = "" }
{
	if (known)
		for (i = 1; i <= count; i++)
			if (where[i] == section && name[i] == key) {
				print line[i]
				used[i] = 1
				next
			}
	print
}
END {
	flush_section()
	for (n = 1; n <= count; n++)
		if (!(n in used)) {
			section = where[n]
			print "\n" section
			flush_section()
		}
}
