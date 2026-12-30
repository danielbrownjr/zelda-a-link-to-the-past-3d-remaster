# Takes the texts and the letters out of a ROM in another language and puts them into a file of their own for the game,
# zelda3_language_<code>.dat:  python3 assets/extract_language.py <ROM>
# See hd2d/language.c. The game itself still comes from the ROM of the USA.
import os, sys, tempfile

def main(rom, target_folder):
  os.chdir(os.path.dirname(os.path.abspath(__file__)))
  import util
  util.load_rom(rom, True)
  lang = util.ROM.language
  if lang == 'us':
    raise Exception('This is the ROM of the USA, its texts are in the game already.')
  import compile_resources, extract_resources, sprite_sheets, text_compression
  with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work:  # both of them write into the folder they are in
    os.chdir(work)
    sprite_sheets.decode_font()
    extract_resources.print_dialogue()
    texts = compile_resources.compress_dialogue(text_compression.dialogue_filename(lang), lang)
    letters, widths = sprite_sheets.encode_font_from_png(lang)
    os.chdir(target_folder)
  if len(texts) != 397:
    raise Exception(f'{len(texts)} texts instead of 397.')
  pack = compile_resources.pack_arrays
  data = pack([b'Zelda3 language 1', lang.encode('utf8'), pack([pack(text_compression.encode_dictionary(lang)), pack(texts)]),
               pack([bytes(letters), bytes(widths)]), bytes([text_compression.uses_new_format(lang) | 2])])
  name = f'zelda3_language_{lang.replace("-", "_")}.dat'
  util.write_file_atomically(name, data)
  print(name)

if __name__ == '__main__':
  rom, folder = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else os.getcwd()
  main(rom, folder)
