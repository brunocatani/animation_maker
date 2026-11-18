"""Prepare the already verified offline hand asset without modifying references."""
from pathlib import Path
import argparse
import shutil

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--offset-maker', type=Path, default=root.parent/'offset_maker')
args = parser.parse_args()
relative = Path('local/assets/Meshes/Actors/Character/CharacterAssets/MaleHands.nif')
source, destination = args.offset_maker/relative, root/relative
if not source.is_file():
    raise SystemExit(f'Prepared native hand asset is missing: {source}')
destination.parent.mkdir(parents=True, exist_ok=True)
if not destination.exists() or destination.read_bytes() != source.read_bytes():
    shutil.copyfile(source, destination)
print(f'Native hand prepared: {destination}')
