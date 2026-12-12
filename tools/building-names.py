#!/usr/bin/env python

"""
OpenStreetMapからOverpass APIを用いて建物名情報を取得し、地図データの座標系に変換する

使用するサービス
================
* データ元: OpenStreetMap (ライセンス: ODbl 1.0 https://www.openstreetmap.org/copyright)
* データ取得API: Overpass API (https://wiki.openstreetmap.org/wiki/Overpass_API)
    * VK Maps Overpass API instance (https://maps.vk.com/osm/tools/overpass/api/)を使用
    (リクエスト無制限、無料に使える)
    * ライセンス: AGPL-3.0

これらを利用して、(建物名, 緯度, 経度)からなるデータを取得

座標系変換
==========
地図データに詳細な座標系の定義が書いてある:
    平面直角座標 9 系（数学座標）／日本測地系（旧座標）
pyproj.Transformerを使うことで座標系変換を行える

座標系:
* OpenStreetMap: WGS84 -> EPSGコード: 4326
* 旧日本測地系         -> EPSGコード: 30169

出力
====
* buildings.csv: APIから取得した原始データ
* buildings-converted.csv: 座標変換、normalizeが行われたデータ(genkはこれを読み込む)
"""

import requests
import pandas as pd
from io import StringIO
from pathlib import Path
from pyproj import Transformer

SCRIPT_DIR_PATH = Path(__file__).resolve().parent
PROJECT_PATH = SCRIPT_DIR_PATH.parent
BUILDINGS_CSV_PATH = PROJECT_PATH / "data" / "buildings.csv"
BUILDINGS_CONVERTED_CSV_PATH = PROJECT_PATH / "data" / "buildings-converted.csv"

QUERY_COLUMNS = [
    "name", "name_en", "name_romaji", "name_int", "amenity", "building", "lon",
    "lat"
]

if (
    not BUILDINGS_CSV_PATH.is_file()
    or not set(QUERY_COLUMNS).issubset(pd.read_csv(BUILDINGS_CSV_PATH, nrows=0).columns)
):
    print("overpassからデータをクエリ中...")
    query = f"""
    [out:csv(name, "name:en", "name:ja-Latn", int_name, amenity, building, ::lon, ::lat; true; ",")]
    [timeout:50]
    [bbox:35.67778076887339,139.74629845909553,
        35.7122324550997,139.7719238098951];

    (
        nwr["amenity"]["name"];
        nwr["building"]["name"];
    );

    out center;
    """

    response = requests.post(
        "https://maps.vk.com/osm/tools/overpass/api/interpreter",
        data={"data": query},
        timeout=60
    )

    if not response.ok:
        print(response.status_code)
        print(response.text)

    response.raise_for_status()
    response.encoding = "utf-8"

    df = pd.read_csv(StringIO(response.text))
    df.columns = QUERY_COLUMNS

    df.to_csv(BUILDINGS_CSV_PATH, index=False)
    print("クエリー成功: .data/buildings.csvに出力しました")
else:
    df = pd.read_csv(BUILDINGS_CSV_PATH)

df["name"] = (
    df["name_en"]
    .fillna(df["name_int"])
    .fillna(df["name_romaji"])
)

# df = df.dropna(subset=["name"]).copy()

# amenity と building の両方を持つ要素は、building を優先する。
df.loc[df["building"].notna(), "amenity"] = pd.NA

df = df.melt(
    id_vars=["name", "name_en", "lon", "lat"],
    value_vars=["building", "amenity"],
    var_name="type",
    value_name="tag_value"
).dropna(subset=["tag_value"])

transformer = Transformer.from_crs(
    "EPSG:4326",
    "EPSG:30169",
    always_xy=True
)

df["x"], df["z"] = transformer.transform(
    df.loc[:, "lon"].to_numpy(),
    df.loc[:, "lat"].to_numpy()
)

df.loc[:, ["name", "name_en", "type", "x", "z"]].to_csv(
    BUILDINGS_CONVERTED_CSV_PATH,
    index=False,
    encoding="utf-8",
    float_format="%.2f"
)

print("座標変換成功: ./data/buildings-converted.csvに出力しました")
