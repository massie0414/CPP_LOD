# LOD（Level of Detail）のサンプル

![LOD（Level of Detail）](docs/lod-eyecatch.png)

カメラからの見え方に応じてモデルの細かさを切り替える「LOD」を、動きで確認できるC++のサンプルプログラムです。距離による切り替え、森を描画したときの三角形の数と処理時間、画面上の大きさによる切り替え、ヒステリシスの効果を試せます。

解説記事: [ゲームプログラミングにおけるLODとは？ C++で距離に応じてモデルを切り替える](https://massie0414.com/index.php/game_production/game-programming/17986/)

実行中の動画: [docs/lod-sample-demo.mp4](docs/lod-sample-demo.mp4)（約77秒、音声なし）

## 必要な環境

- Windows 10 / 11 (x64)
- Visual Studio 2026（「C++ によるデスクトップ開発」ワークロード、ツールセット v145）

描画にはWindows標準のWin32 APIとGDI+を使っているため、外部ライブラリは不要です。3Dの表示も、GPUやグラフィックスAPIの機能ではなく、このサンプルの計算で描いています。木のモデルもプログラムで作っているため、モデルのファイルはありません。

## 実行方法

1. `LodSample.sln` をVisual Studio 2026で開く
2. ツールバーの構成を `Release` にする
3. Ctrl+F5キーで実行する

`Debug` でも動きますが、最適化されないため、モード2の動きが遅くなります。

## 操作

| 操作 | 動作 |
|---|---|
| 1 | 距離でLODを選ぶ |
| 2 | 森を描画する |
| 3 | 画面上の大きさでLODを選ぶ |
| 4 | 境界での切り替えを安定させる |
| C | 条件の切り替え（下の表） |
| V | 木の表示の切り替え（通常 / LODで色分け / ワイヤーフレーム） |
| ← → | 少しずつ戻す / 進める（一時停止します） |
| Space | 一時停止 / 再開 |
| R | 表示中のモードを最初から |
| Esc | 終了 |

| モード | Cキーで切り替わる条件 |
|---|---|
| 1 | カメラを（動かす / 25 mで止める） |
| 2 | LODあり / すべてLOD0 |
| 3 | LODを選ぶ基準（画面上の大きさ / カメラとの距離） |
| 4 | ヒステリシスあり / しきい値が1つ |

## 木のモデル

| モデル | カメラとの距離 | 三角形の数 |
|---|---|---|
| LOD0 | 15 m未満 | 12,000 |
| LOD1 | 15 m以上、40 m未満 | 3,000 |
| LOD2 | 40 m以上 | 500 |

3つとも同じ形を元にしていて、分割の細かさだけが違います。

## 1. 距離でLODを選ぶ

| LOD1 | LOD2 |
|---|---|
| ![18.7 m離れた木](docs/screenshot-distance-lod1.png) | ![41.3 m離れた木](docs/screenshot-distance-lod2.png) |

カメラが5 mから60 mまでを往復します。右上には、選ばれたモデルをいつも同じ大きさで表示します。

```cpp
inline std::size_t SelectLod(const Vector3& camera, const Vector3& object)
{
    // 二乗した値どうしで比べると、平方根の計算を省ける
    const float distanceSquared = Math3D::DistanceSquared(camera, object);
    if (distanceSquared < kLod1Distance * kLod1Distance)
    {
        return 0;
    }
    if (distanceSquared < kLod2Distance * kLod2Distance)
    {
        return 1;
    }
    return 2;
}
```

## 2. 森を描画する

| LODあり | すべてLOD0 |
|---|---|
| ![LODありの森](docs/screenshot-forest-lod.png) | ![すべてLOD0の森](docs/screenshot-forest-lod0.png) |

同じ場面を、LODの有無で比べられます。上の画面では、描画する三角形が1,140,000個から166,000個に減っています。「木の描画にかかった時間」は実際に計測した値で、実行環境によって変わります。

![LODで色分けした森](docs/screenshot-forest-color.png)

Vキーで色分けすると、どの木がどのLODになっているかが分かります。

## 3. 画面上の大きさでLODを選ぶ

| 画面上の大きさ | カメラとの距離 |
|---|---|
| ![大きい木はLOD0、小さい木はLOD1](docs/screenshot-screen-size.png) | ![2本ともLOD2](docs/screenshot-screen-distance.png) |

2本の木は、カメラから同じ距離にあります。距離で選ぶと、ズームで大きく映っている木まで粗いLOD2になります。画面の高さに対する木の高さで選ぶと、大きく映る木だけを詳細なモデルにできます。

```cpp
inline float GetScreenSize(float objectHeight, float distance, float tanHalfFov)
{
    return objectHeight / (2.0f * distance * tanHalfFov);
}
```

このサンプルでは、40%以上をLOD0、15%以上をLOD1、それより小さければLOD2にしています。

## 4. 境界での切り替えを安定させる

![ヒステリシスありとなしの切り替えの比較](docs/screenshot-hysteresis.png)

カメラが15 m付近で揺れると、しきい値が1つの場合はLOD0とLOD1が何度も入れ替わります。遠ざかるときは16 m、近づくときは14 mで切り替えると、14～16 mの間は現在のLODを維持できます。下の帯は、それぞれの方法で選ばれたLODの移り変わりです。

## ファイル構成

| ファイル | 内容 |
|---|---|
| `LodSample.sln` | ソリューション |
| `LodSample/Lod.h` | LODの選択（距離、画面上の大きさ、ヒステリシス） |
| `LodSample/TreeMesh.h` | 3段階の木のモデル |
| `LodSample/Renderer.h` | 三角形を塗る3D描画 |
| `LodSample/Math3D.h` | ベクトルの計算 |
| `LodSample/main.cpp` | ウィンドウ、操作、表示の処理 |
| `docs/` | スクリーンショット、実行中の動画、アイキャッチ画像 |
