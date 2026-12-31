# ビルボード（Billboard）のサンプル

![ビルボード（Billboard）](docs/billboard-eyecatch.png)

3D空間の板をカメラへ向けるビルボードの計算を、動きで確認できるC++のサンプルプログラムです。球面ビルボードと円筒ビルボードの違い、外積による姿勢の計算、頂点を直接計算する方法、LODとの組み合わせを試せます。

解説記事: [ゲームプログラミングにおけるビルボード（Billboard）とは？仕組み・種類・実装方法](https://massie0414.com/index.php/game_production/game-programming/17126/)

実行中の動画: [docs/billboard-sample-demo.mp4](docs/billboard-sample-demo.mp4)（64秒、音声なし）

## 必要な環境

- Windows 10 / 11 (x64)
- Visual Studio 2026（「C++ によるデスクトップ開発」ワークロード、ツールセット v145）

描画にはWindows標準のWin32 APIとGDI+を使っているため、外部ライブラリは不要です。

## 実行方法

1. `BillboardSample.sln` をVisual Studio 2026で開く
2. F5キーで実行する

## 操作

| 操作 | 動作 |
|---|---|
| 1 | ビルボードの基本 |
| 2 | 球面ビルボードと円筒ビルボード |
| 3 | 外積で姿勢を作る |
| 4 | 頂点を直接計算する（パーティクル） |
| 5 | LODとの組み合わせ |
| C | 条件の切り替え（下の表） |
| ← → | 少しずつ戻す / 進める（一時停止します） |
| 「外から見た様子」をドラッグ | 視点を回転 |
| Space | 一時停止 / 再開 |
| R | 表示中のモードを最初から |
| Esc | 終了 |

| モード | Cキーで切り替わる条件 |
|---|---|
| 1 | ビルボード（あり / なし） |
| 2 | 板の絵（木 / 煙） |
| 3 | 別の基準軸（あり / なし） |
| 4 | 板の軸（カメラと共有 / 1枚ずつ計算） |
| 5 | LOD（あり / なし） |

左上は場面を外から見た様子、左下は場面の中のカメラに映る画面です。板の黄色や青の枠は、四角形の範囲を示しています。

## 座標系

Xが右、Yが上、Zが奥に向かって増える左手系です。床の高さは0です。

## 1. ビルボードの基本

カメラが木とキャラクターの周りを回ります。木は円筒ビルボード、頭上のHPバーは球面ビルボードです。

| ビルボードあり | ビルボードなし |
|---|---|
| ![木とHPバーが正面から見える画面](docs/screenshot-basic.png) | ![板が斜めになって細く見える画面](docs/screenshot-basic-off.png) |

「見かけの幅」は、板の正面とカメラの方向の内積です。1（100%）なら正面、0なら真横から見ています。

## 2. 球面ビルボードと円筒ビルボード

カメラが上下に動き、2種類の板を見下ろします。

| 木 | 煙 |
|---|---|
| ![球面の木だけが倒れている画面](docs/screenshot-types-tree.png) | ![円筒の煙だけがつぶれている画面](docs/screenshot-types-smoke.png) |

| 種類 | 向き | 向いているもの |
|---|---|---|
| 球面 | 上下左右を含めてカメラへ向ける | 煙、火花、HPバー |
| 円筒 | Y軸を固定し、水平方向だけカメラへ向ける | 木、人物 |

円筒ビルボードは、カメラへの方向の高さを0にしてから姿勢を求めます。

```cpp
Vector3 direction = cameraPosition - position;
direction.y = 0.0f; // 高さの差を無視する
```

## 3. 外積で姿勢を作る

![Forward・Right・Upの3つの軸を表示した画面](docs/screenshot-axes.png)

```cpp
basis.forward = Normalize(cameraPosition - position);
basis.right = Normalize(Cross(kWorldUp, basis.forward));
basis.up = Cross(basis.forward, basis.right);
```

カメラが真上に来ると、WorldUpとForwardが平行になり、外積の長さが0になります。このサンプルでは、代わりにカメラの上方向を基準軸に使います。

| 別の基準軸あり | 別の基準軸なし |
|---|---|
| ![真上から見ても木が正面を向く画面](docs/screenshot-axes-helper.png) | ![板の向きが決まらない画面](docs/screenshot-axes-parallel.png) |

`SphericalBillboard` と `CylindricalBillboard` は、姿勢が決まらないときは値を返しません（`std::nullopt`）。

### 絵の左右

板の正面をカメラへ向けると、板のRightはカメラから見て左を向きます。そのまま絵の右方向に使うと左右が反対になるので、`ToBoardAxes` で符号を反対にしています。

## 4. 頂点を直接計算する

40枚の板で、たき火の炎と煙を描きます。

```cpp
// Vertex = P + Right * x + Up * y
return position + axes.right * localX + axes.up * localY;
```

| カメラの軸を共有 | 1枚ずつ計算 |
|---|---|
| ![板が画面と平行に並ぶ画面](docs/screenshot-particles.png) | ![板が1枚ずつカメラを向く画面](docs/screenshot-particles-individual.png) |

| 板の軸 | 板ごとの外積 | 板の向き |
|---|---|---|
| カメラのRightとUpを共有 | なし | 画面と平行（画面の端ほど、カメラの方向とずれる） |
| 1枚ずつ計算 | 2回ずつ | カメラの位置を正確に向く |

このサンプルではCPUで計算しています。頂点シェーダーでも同じ式を使えます。

## 5. LODとの組み合わせ

カメラからの距離に応じて、木の描き方を切り替えます。根元の印の色が、使っている形を示します。

| 印 | 距離 | 形 | 1本の三角形 |
|---|---|---|---|
| 赤 | 4未満 | 詳細なモデル | 42 |
| 黄 | 4以上7未満 | 低ポリゴンモデル | 11 |
| 青 | 7以上 | 円筒ビルボード | 2 |

| LODあり | LODなし |
|---|---|
| ![遠くの木をビルボードで描く画面](docs/screenshot-lod.png) | ![すべての木を詳細なモデルで描く画面](docs/screenshot-lod-off.png) |

三角形の数は、画面に映らない木も含めた28本の合計です。

## ファイル構成

| ファイル | 内容 |
|---|---|
| `BillboardSample.sln` | ソリューション |
| `BillboardSample/Billboard.h` | ビルボードの姿勢、板の頂点、カメラの計算 |
| `BillboardSample/main.cpp` | ウィンドウ、操作、描画の処理 |
| `docs/` | スクリーンショット、実行中の動画、アイキャッチ画像 |
