// Copy of the firmware's built-in ringtones (firmware/components/jx_core/jrt_builtins.cpp), so the editor can open them
// as starting points. Keep in sync by hand; unknown keys reported by the device are simply not editable.
export const BUILTIN_JRT: Record<string, string> = {
  "dawn": "JRT1 name=\"Dawn\" tempo=72 wave=tri env=pad\nG4/4 C5/4 E5/2  D5/4 G4/4 B4/2  E5/4 G5/4 C6/2. r/4\nA5/4 G5/4 E5/4 D5/4  C5/1 r/2\n",
  "chime": "JRT1 name=\"Chime\" tempo=100 wave=sin env=bell\nC6/8 G5/8 E5/8 G5/8 C6/4 r/8 D6/8 A5/8 F5/8 A5/8 D6/2 r/4\nE6/8 B5/8 G5/8 B5/8 E6/2 r/2\n",
  "pulse": "JRT1 name=\"Pulse\" tempo=136 wave=sq env=pluck\nA4/8 A4/8 E5/8 A4/8 A5/8 A4/8 E5/8 A4/8  C5/8 C5/8 G5/8 C5/8 C6/8 C5/8 G5/8 C5/8\nG4/8 G4/8 D5/8 G4/8 G5/8 G4/8 D5/8 G4/8  F4/8 F4/8 C5/8 F4/8 E5/4 r/8 E5/8\n",
  "birds": "JRT1 name=\"Birds\" tempo=150 wave=sin env=pluck\nr/8 G6/32 B6/32 G6/32 B6/32 D7/16 r/4  E6/32 G6/32 E6/32 A6/16 r/8 C7/16 B6/16 r/4\nD6/32 F#6/32 A6/32 D7/16 r/8 B6/32 A6/32 G6/16 r/2\n",
  "retro": "JRT1 name=\"Retro\" tempo=150 wave=sq env=pluck\nC5/16 E5/16 G5/16 C6/16 G5/16 E5/16 C5/16 r/16  A4/16 C5/16 E5/16 A5/16 E5/16 C5/16 A4/16 r/16\nF4/16 A4/16 C5/16 F5/16 C5/16 A4/16 F4/16 r/16  G4/16 B4/16 D5/16 G5/16 B5/8 r/8\n",
  "rise": "JRT1 name=\"Rise\" tempo=104 wave=tri env=pad\nC4/4 D4/4 E4/4 G4/4  A4/4 C5/4 D5/4 E5/4  G5/4 A5/4 C6/4 D6/4  E6/2. r/4\n",
  "soft": "JRT1 name=\"Soft\" tempo=66 wave=sin env=pad\nE5/2 G5/4 E5/4 D5/2. r/4  C5/2 D5/4 E5/4 G5/1 r/2\n",
  "siren": "JRT1 name=\"Siren\" tempo=120 wave=sq env=organ\nB5/4 F5/4 B5/4 F5/4 B5/4 F5/4 B5/4 F5/4  C6/8 G5/8 C6/8 G5/8 C6/8 G5/8 C6/8 G5/8 r/8\n",
  "ocean": "JRT1 name=\"Ocean\" tempo=60 wave=sin env=pad\nD5/2 A4/2 F5/2 D5/2  E5/2 B4/2 G5/1 r/2\n",
  "neon": "JRT1 name=\"Neon\" tempo=124 wave=saw env=pluck\nE5/8 E5/8 r/8 G5/8 E5/8 r/8 D5/8 r/8  C5/8 C5/8 r/8 E5/8 C5/8 r/8 B4/4\nA4/8 A4/8 r/8 C5/8 A4/8 r/8 G4/8 r/8  B4/8 D5/8 G5/8 B5/4. r/4\n",
};
