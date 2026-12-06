/* Run from an Amiga Shell: RX <path>/timestamp_regression.rexx [DOPUS.1]
   Start RexxMast and the DOpus build under test. In Settings > Environment
   > Copy, enable Also copy source's Datestamp and click Use.
   The script creates and removes its own drawer in RAM:. */

options results
numeric digits 12
parse arg port
if port = '' then port = 'DOPUS.1'
address value port

root = 'RAM:DOpus-Timestamp-Test'
copyDir = root'/copy'
madeRoot = 0
src = 0
dst = 0
status = 10
signal on syntax

call expect show('P', port), 'Start Directory Opus on' port
call expect ~exists(root), root 'already exists; move it before running this test.'
call dos 'C:MakeDir' root
madeRoot = 1
call dos 'C:MakeDir' copyDir

oldDate = '16-09-89 15:25:52'
call fixture root'/dated.txt'
call fixture root'/original.txt'
call dos 'C:SetDate' root'/dated.txt' oldDate
call dos 'C:SetDate' root'/original.txt' oldDate

src = opus('lister new inactive mode name' root)
dst = opus('lister new inactive mode name' copyDir)
call opus 'lister wait' src
call opus 'lister wait' dst

datedBefore = stamp(src, 'dated.txt')
originalBefore = stamp(src, 'original.txt')

/* A real copy of the same source proves that Copy Datestamp is enabled. */
call opus 'command original wait source' src 'dest' dst 'Copy NAME=original.txt QUIET'
call reread dst, copyDir
copied = stamp(dst, 'original.txt')
call expect copied = originalBefore, 'Copy did not preserve the old timestamp:' copied,
    'instead of' originalBefore'. Enable Copy > Datestamp.'

/* New files bracket the operations using the guest filesystem clock. */
call opus 'lister select' src 'dated.txt on'
call fixture copyDir'/before'
call opus 'command original wait source' src 'DateStamp DATE=""'
call fixture copyDir'/between'
call opus 'command original wait source' src 'Duplicate NAME=original.txt NEWNAME=duplicate.txt QUIET'
call fixture copyDir'/after'

call reread src, root
call reread dst, copyDir
before = stamp(dst, 'before')
between = stamp(dst, 'between')
after = stamp(dst, 'after')
call expect (datedBefore < before) & (originalBefore < before), 'The fixture timestamps are not in the past.'

dated = stamp(src, 'dated.txt')
call expect (dated >= before) & (dated <= between), 'DateStamp DATE="" yielded' dated,
    'instead of a timestamp between' before 'and' between
say 'PASS: DateStamp DATE="" dated the selected file to now.'

original = stamp(src, 'original.txt')
call expect original = originalBefore, 'The unselected original changed timestamp from' originalBefore 'to' original
duplicate = stamp(src, 'duplicate.txt')
call expect (duplicate >= between) & (duplicate <= after), 'Duplicate yielded' duplicate,
    'instead of a new timestamp between' between 'and' after'. The original was' originalBefore'.'
say 'PASS: Duplicate used a new timestamp with Copy Datestamp enabled.'
status = 0
signal cleanup

opus:
    parse arg request
    request
    reply = result
    call expect rc = 0, request '(RC' rc')'
    return reply

dos:
    parse arg shellCommand
    address command shellCommand
    call expect rc = 0, shellCommand '(RC' rc')'
    return

reread:
    parse arg lister, path
    call opus 'lister read' lister path 'force'
    call opus 'lister wait' lister
    return

stamp:
    parse arg handle, name
    /* Lister query entry reports seconds since 1 Jan 1978 in word five. */
    details = opus('lister query' handle 'entry' name)
    seconds = word(details, 5)
    call expect datatype(seconds, 'W'), 'Missing timestamp for' name':' details
    return seconds

fixture:
    parse arg file
    call expect open('fixture', file, 'W'), 'Cannot create' file
    written = writech('fixture', 'fixture')
    call close 'fixture'
    call expect written = 7, 'Cannot write' file
    return

expect:
    parse arg ok, problem
    if ok then return
    say 'FAIL:' problem
    signal cleanup

syntax:
    say 'FAIL: ARexx error' rc 'at line' sigl

cleanup:
    signal off syntax
    if show('P', port) then do
        if dst ~= 0 then 'lister close' dst
        if src ~= 0 then 'lister close' src
    end
    if madeRoot then do
        address command 'C:Delete' root 'ALL QUIET'
        if rc ~= 0 then do
            say 'FAIL: Could not remove' root '(RC' rc')'
            status = 10
        end
    end
    exit status
