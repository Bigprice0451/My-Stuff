"""Transfer Chloe's separate actor-space interaction atlas to fitted skin."""
import numpy as np
from scipy.spatial import cKDTree


class InteractionAtlas:
    def __init__(self, pak, head):
        geometry = pak.geometry()
        meshes = pak.pointer(geometry + 40)
        # Only the first LOD surfaces that cover the body. Exclude equipment,
        # belt attachments, damage overlays, eyes and hair.
        ordinals = (11,) if head else (3, 4, 5, 7, 8, 9, 10)
        points, maps = [], []
        for ordinal in ordinals:
            mesh = meshes + ordinal * 176
            streams = pak.pointer(mesh + 56)
            channels = {}
            for j in range(pak.unpack("<I", mesh + 44)[0]):
                row = streams + j * 24
                semantic = pak.data[pak.pointer(row + 8)]
                if semantic in (0, 11):
                    dtype, width = ("<f4", 3) if semantic == 0 else ("<f2", 2)
                    values = np.frombuffer(pak.data, dtype, pak.unpack("<I", row + 4)[0] // np.dtype(dtype).itemsize,
                                           pak.pointer(row + 16))
                    channels[semantic] = values.reshape(-1, width).astype(float)
            points.append(channels[0])
            maps.append(channels[11])
        positions = np.concatenate(points)
        interaction = np.concatenate(maps)
        # The retail head and lower legs use a shared frontal projection.
        # Fit it to the retail asset, then transfer the local deviations that
        # account for the rest pose of the arms, shoulders and collar.
        calibration = points[0]
        design = np.column_stack((calibration[:, :2], np.ones(len(calibration))))
        self.projection = np.linalg.lstsq(design, maps[0], rcond=None)[0]
        self.tree = cKDTree(positions)
        self.residual = interaction - self.project(positions)

    def project(self, positions):
        return positions[:, :2] @ self.projection[:2] + self.projection[2]

    def encode(self, raw_positions):
        positions = np.frombuffer(raw_positions, "<f4").reshape(-1, 3)
        distance, near = self.tree.query(positions, k=8)
        weights = 1 / np.maximum(distance, 1e-7)**2
        correction = np.einsum("ij,ijk->ik", weights / weights.sum(axis=1)[:, None], self.residual[near])
        return np.clip(self.project(positions) + correction, 0, 1).astype("<f2").tobytes()

class CollarAtlas:
    """Use one dynamic weather coordinate at each welded head/body vertex."""
    def __init__(self, head_atlas, folder, streams):
        def points(part):
            with np.load(folder/streams[part]["file"]) as source:
                return source["position"].view("<f4").reshape(-1,3).round(5)
        body=set(map(tuple,points("Body")))
        boundary={tuple(v) for v in points("G9 Head") if tuple(v) in body}
        if len(boundary)<30:
            raise ValueError("Cannot find the native weather boundary")
        self.edge=cKDTree(np.array(sorted(boundary)))
        self.head=head_atlas

    def blend(self, positions, body_uv):
        xyz=np.frombuffer(positions,"<f4").reshape(-1,3)
        distance,_=self.edge.query(xyz)
        use=distance<.07
        if not use.any():
            return body_uv
        head=np.frombuffer(self.head.encode(xyz[use].tobytes()),"<f2").reshape(-1,2)
        uv=np.frombuffer(body_uv,"<f2").reshape(-1,2).astype(float)
        t=np.clip((distance[use]-.0001)/.0699,0,1)
        t=(t*t*(3-2*t))[:,None]
        uv[use]=head*(1-t)+uv[use]*t
        return uv.astype("<f2").tobytes()
