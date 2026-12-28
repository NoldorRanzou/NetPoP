#!/usr/bin/perl
# NetPoP: builds the sample Deathmatch arenas from the drawings below: levels/arena1.dat, for up to 8 players,
# and levels/arena2.dat, a small one for 2 to 4.
# This file is part of NetPoP, based on SDLPoP (GPL v3 or later).
# Usage, from the NetPoP folder:  perl tools/make_arena.pl
#
# Each drawing is 40 or 20 tiles wide (4 or 2 rooms) and 6 tiles high (2 rooms). The left and right sides are connected.
#   #  wall        .  hole           _  floor          t  floor with a torch   p  pillar
#   d  debris      ^  spikes         ~  loose floor    C  chomper              g  gate
#   B  button that opens the gate    @  spawn point (one per room)
# Potions: h heal, L extra life, f slow fall, i upside down, x poison, o open the gate, S strength, D shield, G shadow
use strict; use warnings;

my @big = (
#	 0         1         2         3
#	 0123456789012345678901234567890123456789
	'_t@__..h_p_t__D..__t_f__p..t__i___t__p__',
	'__..t__p_t__..t__G~___..t@_pd___..#BLg_t',
	'__t__h..p___^_@t..__p_t_x_..t__p___..t@_',
	't_..p__t_x__..t__oS__p..t~__p#B#..__t_p_',
	'@_t___..pd_~th@_..___t__p_..__t___@_..t_',
	'__p_t_x__t___p__t_S_t__^_p@_t__C_h_p_t__',
);
my @small = (
#	 0         1
#	 01234567890123456789
	'_t_@_..h_p_@t_D..t__',
	'__..t__p_t_h..t__~_p',
	'_p_t_x..t__t_f_..__t',
	'_t..p__@_St_..@__p_t',
	'_h_t_..d_p__G_t..__x',
	't_p__L_^_t_tp__h_t__',
);

my %tile = (
	'#' => [20, 0], '.' => [0, 0],  '_' => [1, 0],  't' => [19, 0], 'p' => [3, 0], 'd' => [14, 0], '^' => [2, 0],
	'~' => [11, 0], 'C' => [18, 0], 'g' => [4, 2],  'B' => [15, 0], '@' => [1, 0],
	'h' => [10, 1], 'L' => [10, 2], 'f' => [10, 3], 'i' => [10, 4], 'x' => [10, 5], 'o' => [10, 6],
	'S' => [10, 7], 'D' => [10, 8], 'G' => [10, 9],
);
sub build {
	my ($file, @map) = @_;
	my $width = length $map[0];
	my $columns = $width / 10; # of rooms
	my $rooms = 2 * $columns;

	# Holes stay away from the sides of each room, so that nobody falls through one that couldn't be seen from the room
	# before, and pillars, walls, gates and chompers need a ceiling.
	my $is_hole = sub { my ($x, $y) = @_; return $y >= 0 && substr($map[$y], $x, 1) =~ /[.~]/; };
	for my $y (0 .. 5) {
		die "Row $y is not $width tiles wide\n" unless length $map[$y] == $width;
		for my $x (0 .. $width - 1) {
			my $letter = substr($map[$y], $x, 1);
			die "Hole at the side of a room: row $y, column $x\n" if $letter eq '.' && $x % 10 =~ /[0189]/;
			die "Hole under another hole: row $y, column $x\n" if $is_hole->($x, $y) && $is_hole->($x, $y - 1);
			die "No ceiling: row $y, column $x\n" if $letter =~ /[p#gC]/ && $is_hole->($x, $y - 1);
		}
	}

	my (@fg, @bg, @guard, $gate);
	@fg = (0) x 720; @bg = (0) x 720; @guard = (30) x 24;
	for my $y (0 .. 5) {
		for my $x (0 .. $width - 1) {
			my $letter = substr($map[$y], $x, 1);
			my $room = int($y / 3) * $columns + int($x / 10);  # 0 = room 1
			my $pos = ($y % 3) * 10 + $x % 10;
			my $t = $tile{$letter} or die "Unknown letter $letter\n";
			($fg[$room * 30 + $pos], $bg[$room * 30 + $pos]) = @$t;
			$guard[$room] = $pos if $letter eq '@' && $guard[$room] == 30;
			$gate = [$room + 1, $pos] if $letter eq 'g';
		}
	}
	die "The \"open\" potion presses the first tile of room 8: it must be a button\n" if "@map" =~ /o/ && $fg[7 * 30] != 15;
	my @links;  # left, right, up, down of each room
	for my $room (0 .. $rooms - 1) {
		my $row = int($room / $columns); my $col = $room % $columns;
		push @links, $row * $columns + ($col - 1) % $columns + 1, $row * $columns + ($col + 1) % $columns + 1,
			$row ? $room - $columns + 1 : 0, $row ? 0 : $room + $columns + 1;
	}
	push @links, (0) x ((24 - $rooms) * 4);
	my @link1 = (0) x 256; my @link2 = (0) x 256;
	if ($gate) {
		$link1[0] = 0x80 | (($gate->[0] & 3) << 5) | $gate->[1];  # 0x80: last tile of this button
		$link2[0] = ($gate->[0] >> 2) << 5;
	}
	my @xs = map { $_ < $rooms ? 10 + $_ % $columns : 255 } 0 .. 23;
	my @ys = map { $_ < $rooms ? 10 + int($_ / $columns) : 255 } 0 .. 23;
	my $arena = pack('C*', @fg, @bg, @link1, @link2, @links, $rooms, @xs, @ys, (0) x 15,
		1, $guard[0], 0, (0) x 4,          # starting place
		@guard, map({ $_ % 2 ? 255 : 0 } 0 .. 23), (0) x 24, (0) x 24, (0) x 24, (0) x 24, map({ $_ < $rooms ? 1 : 0 } 0 .. 23), (0) x 18);
	die 'Wrong size: ' . length($arena) . "\n" unless length $arena == 2305;

	# The other levels are the original ones, so that level editors find a complete file.
	my ($data, @table) = ('');
	for my $number (0 .. 15) {
		my $level = $arena;
		if ($number != 1) {
			open my $in, '<:raw', "data/LEVELS/res" . (2000 + $number) . '.bin' or die "Run this from the NetPoP folder\n";
			local $/; $level = <$in>;
		}
		push @table, [2000 + $number, 6 + length $data, length $level];
		$data .= pack('C', 255 - unpack('%8C*', $level)) . $level;
	}
	open my $out, '>:raw', $file or die "Cannot write $file\n";
	print $out pack('Vv', 6 + length $data, 2 + 8 * @table), $data, pack('v', scalar @table), map { pack('vVv', @$_) } @table;
	close $out;
	print "$file written\n";
}

build('levels/arena1.dat', @big);
build('levels/arena2.dat', @small);
