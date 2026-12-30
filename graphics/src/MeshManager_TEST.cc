/*
 * Copyright (C) 2016 Open Source Robotics Foundation
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
*/

#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <string>

#include "gz/common/ColladaLoader.hh"
#include "gz/common/Console.hh"
#include "gz/common/Material.hh"
#include "gz/common/Mesh.hh"
#include "gz/common/Skeleton.hh"
#include "gz/common/SkeletonAnimation.hh"
#include "gz/common/SubMesh.hh"
#include "gz/common/MeshManager.hh"
#include "gz/common/Util.hh"

#include "gz/common/testing/AutoLogFixture.hh"
#include "gz/common/testing/TestPaths.hh"

using namespace gz;

// Only runs each test once. For cases where the GZ_MESH_FORCE_ASSIMP
// does not affect the behavior of the test
class MeshManager : public common::testing::AutoLogFixture {
  protected: void TearDown() override
  {
    common::MeshManager::Instance()->RemoveAll();
    common::testing::AutoLogFixture::TearDown();
  }
};

// Runs the test twice, once each for GZ_MESH_FORCE_ASSIMP=true and false
// to test both custom mesh loaders and AssimpLoader
class MeshManagerLoad : public common::testing::AutoLogFixture,
                    public testing::WithParamInterface<bool> {
  protected: void SetUp() override
  {
    common::testing::AutoLogFixture::SetUp();

    this->forceAssimpEnv = this->GetParam();
    if (this->forceAssimpEnv)
    {
      common::setenv("GZ_MESH_FORCE_ASSIMP", "true");
    }
    else
    {
      common::setenv("GZ_MESH_FORCE_ASSIMP", "false");
    }
    common::MeshManager::Instance()->SetAssimpEnvs();
  }

  protected: void TearDown() override
  {
    common::unsetenv("GZ_MESH_FORCE_ASSIMP");
    common::MeshManager::Instance()->SetAssimpEnvs();
    common::MeshManager::Instance()->RemoveAll();
    common::testing::AutoLogFixture::TearDown();
  }

  protected: bool forceAssimpEnv = false;
};

INSTANTIATE_TEST_SUITE_P(
    ForceAssimpScenarios,
    MeshManagerLoad,
    testing::Bool());

#ifndef _WIN32
/////////////////////////////////////////////////
TEST_F(MeshManager, CreateExtrudedPolyline)
{
  // test extrusion of a path with two subpaths:
  // a smaller square inside a bigger square.
  // The smaller square should be treated as a hole inside the bigger square.
  std::vector<std::vector<gz::math::Vector2d> > path;
  std::vector<gz::math::Vector2d> subpath01;
  subpath01.emplace_back(0, 0);
  subpath01.emplace_back(1, 0);
  subpath01.emplace_back(1, 1);
  subpath01.emplace_back(0, 1);
  subpath01.emplace_back(0, 0);

  std::vector<gz::math::Vector2d> subpath02;
  subpath02.emplace_back(0.25, 0.25);
  subpath02.emplace_back(0.25, 0.75);
  subpath02.emplace_back(0.75, 0.75);
  subpath02.emplace_back(0.75, 0.25);
  subpath02.emplace_back(0.25, 0.25);

  path.push_back(subpath01);
  path.push_back(subpath02);

  std::string meshName = "extruded_path";
  double height = 10.0;
  common::MeshManager::Instance()->CreateExtrudedPolyline(
      meshName, path, height);

  // check mesh
  EXPECT_TRUE(common::MeshManager::Instance()->HasMesh(meshName));
  const common::Mesh *mesh =
    common::MeshManager::Instance()->MeshByName(meshName);
  EXPECT_TRUE(mesh != nullptr);

  unsigned int submeshCount = mesh->SubMeshCount();
  EXPECT_EQ(submeshCount, 1u);

  // check submesh bounds
  auto submesh = mesh->SubMeshByIndex(0).lock();
  EXPECT_TRUE(submesh != nullptr);
  EXPECT_EQ(gz::math::Vector3d(0, 0, 0), submesh->Min());
  EXPECT_EQ(gz::math::Vector3d(1.0, 1.0, 10.0), submesh->Max());

  // check vertices
  for (unsigned int i = 0; i < submesh->VertexCount(); ++i)
  {
    gz::math::Vector3d v = submesh->Vertex(i);

    // check no vertices are in the region of the hole
    EXPECT_FALSE((v.X() > 0.25 && v.X() < 0.75));
    EXPECT_FALSE((v.Y() > 0.25 && v.Y() < 0.75));

    // check extruded height
    EXPECT_TRUE((gz::math::equal(v.Z(), 0.0) ||
          gz::math::equal(v.Z(), 10.0)));
  }

  // verify same number of normals and vertices
  EXPECT_EQ(submesh->VertexCount(), submesh->NormalCount());

  // check normals
  for (unsigned int i = 0; i < submesh->NormalCount(); ++i)
  {
    gz::math::Vector3d v = submesh->Vertex(i);
    gz::math::Vector3d n = submesh->Normal(i);

    // vertex at 0 could be a bottom face or side face
    if (gz::math::equal(v.Z(), 0.0))
    {
      if (gz::math::equal(n.Z(), 0.0))
      {
        // side face - check non-zero normal
        EXPECT_TRUE(!(gz::math::equal(n.X(), 0.0) &&
              gz::math::equal(n.Y(), 0.0)));
      }
      else
      {
        // bottom face - normal in -z direction
        EXPECT_TRUE((n == -gz::math::Vector3d::UnitZ) ||
            (gz::math::equal(n.Z(), 0.0)));
      }
    }

    // vertex at height could be a top face or side face
    if (gz::math::equal(v.Z(), 10.0))
    {
      if (gz::math::equal(n.Z(), 0.0))
      {
        // side face - check non-zero normal
        EXPECT_TRUE(!(gz::math::equal(n.X(), 0.0) &&
              gz::math::equal(n.Y(), 0.0)));
      }
      else
      {
        // top face - normal in +z direction
        EXPECT_TRUE((n == gz::math::Vector3d::UnitZ) ||
            (gz::math::equal(n.Z(), 0.0)));
      }
    }
  }
}

/////////////////////////////////////////////////
TEST_F(MeshManager, CreateExtrudedPolylineClosedPath)
{
  // test extrusion of a path that has two closed subpaths, i.e.,
  // first and last vertices are the same.
  // The following two subpaths form the letter 'A'.
  std::vector<std::vector<gz::math::Vector2d> > path2;
  std::vector<gz::math::Vector2d> subpath03;
  subpath03.emplace_back(2.27467, 1.0967);
  subpath03.emplace_back(1.81094, 2.35418);
  subpath03.emplace_back(2.74009, 2.35418);

  std::vector<gz::math::Vector2d> subpath04;
  subpath04.emplace_back(2.08173, 0.7599);
  subpath04.emplace_back(2.4693, 0.7599);
  subpath04.emplace_back(3.4323, 3.28672);
  subpath04.emplace_back(3.07689, 3.28672);
  subpath04.emplace_back(2.84672, 2.63851);
  subpath04.emplace_back(1.7077, 2.63851);
  subpath04.emplace_back(1.47753, 3.28672);
  subpath04.emplace_back(1.11704, 3.28672);

  path2.push_back(subpath03);
  path2.push_back(subpath04);

  std::string meshName = "extruded_path_closed";
  double height = 2.0;
  common::MeshManager::Instance()->CreateExtrudedPolyline(
      meshName, path2, height);

  // check mesh
  EXPECT_TRUE(common::MeshManager::Instance()->HasMesh(meshName));
  const common::Mesh *mesh =
    common::MeshManager::Instance()->MeshByName(meshName);
  EXPECT_TRUE(mesh != nullptr);

  unsigned int submeshCount = mesh->SubMeshCount();
  EXPECT_EQ(submeshCount, 1u);

  // check submesh bounds
  auto submesh = mesh->SubMeshByIndex(0).lock();
  EXPECT_TRUE(submesh != nullptr);
  EXPECT_EQ(submesh->Min(), gz::math::Vector3d(1.11704, 0.7599, 0));
  EXPECT_EQ(submesh->Max(), gz::math::Vector3d(3.4323, 3.28672, 2.0));

  for (unsigned int i = 0; i < submesh->VertexCount(); ++i)
  {
    gz::math::Vector3d v = submesh->Vertex(i);

    // check no vertices are in the region of the hole using a point-in-polygon
    // algorithm
    bool pointInPolygon = false;
    for (unsigned int j = 0, k = subpath03.size()-1; j < subpath03.size();
        k = ++j)
    {
      if (((subpath03[j].Y() > v.Y()) != (subpath03[k].Y() > v.Y())) &&
          (v.X() < (subpath03[k].X()-subpath03[j].X()) *
           (v.Y()-subpath03[j].Y()) /
         (subpath03[k].Y()-subpath03[j].Y()) + subpath03[j].X()) )
      {
       pointInPolygon = !pointInPolygon;
      }
    }
    EXPECT_FALSE(pointInPolygon);

    // check extruded height
    EXPECT_TRUE((gz::math::equal(v.Z(), 0.0) ||
          gz::math::equal(v.Z(), 2.0)));
  }

  // verify same number of normals and vertices
  EXPECT_EQ(submesh->VertexCount(), submesh->NormalCount());

  // check normals
  for (unsigned int i = 0; i < submesh->NormalCount(); ++i)
  {
    gz::math::Vector3d v = submesh->Vertex(i);
    gz::math::Vector3d n = submesh->Normal(i);

    // vertex at 0 could be a bottom face or side face
    if (gz::math::equal(v.Z(), 0.0))
    {
      if (gz::math::equal(n.Z(), 0.0))
      {
        // side face - check non-zero normal
        EXPECT_TRUE(!(gz::math::equal(n.X(), 0.0) &&
                      gz::math::equal(n.Y(), 0.0)));
      }
      else
      {
        // bottom face - normal in -z direction
        EXPECT_TRUE((n == -gz::math::Vector3d::UnitZ) ||
                    (gz::math::equal(n.Z(), 0.0)));
      }
    }

    // vertex at height could be a top face or side face
    if (gz::math::equal(v.Z(), 10.0))
    {
      if (gz::math::equal(n.Z(), 0.0))
      {
        // side face - check non-zero normal
        EXPECT_TRUE(!(gz::math::equal(n.X(), 0.0) &&
                      gz::math::equal(n.Y(), 0.0)));
      }
      else
      {
        // top face - normal in +z direction
        EXPECT_TRUE((n == gz::math::Vector3d::UnitZ) ||
                    (gz::math::equal(n.Z(), 0.0)));
      }
    }
  }
}

/////////////////////////////////////////////////
TEST_F(MeshManager, CreateExtrudedPolylineInvalid)
{
  // test extruding invalid polyline
  std::vector<std::vector<gz::math::Vector2d> > path;
  std::vector<gz::math::Vector2d> subpath01;
  subpath01.emplace_back(0, 0);
  subpath01.emplace_back(0, 1);
  subpath01.emplace_back(0, 2);

  path.push_back(subpath01);

  std::string meshName = "extruded_path_invalid";
  double height = 10.0;
  common::MeshManager::Instance()->CreateExtrudedPolyline(
      meshName, path, height);

  // check mesh does not exist due to extrusion failure
  EXPECT_TRUE(!common::MeshManager::Instance()->HasMesh(meshName));
}
#endif

/////////////////////////////////////////////////
TEST_F(MeshManager, Remove)
{
  auto *mgr = common::MeshManager::Instance();

  EXPECT_FALSE(mgr->HasMesh("box"));
  mgr->CreateBox("box",
      gz::math::Vector3d(1, 1, 1),
      gz::math::Vector2d(0, 0));
  EXPECT_TRUE(mgr->HasMesh("box"));

  mgr->CreateSphere("sphere", 1.0, 1, 1);
  EXPECT_TRUE(mgr->HasMesh("sphere"));

  EXPECT_TRUE(mgr->RemoveMesh("box"));
  EXPECT_FALSE(mgr->HasMesh("box"));
  EXPECT_TRUE(mgr->HasMesh("sphere"));

  mgr->RemoveAll();
  EXPECT_FALSE(mgr->HasMesh("sphere"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, ConvexDecomposition)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *boxMesh = mgr->Load(
      common::testing::TestFile("data", "box.dae"));

  ASSERT_NE(nullptr, boxMesh);
  EXPECT_EQ(1u, boxMesh->SubMeshCount());

  std::size_t maxConvexHulls = 4;
  std::size_t resolution = 1000;
  auto submesh = boxMesh->SubMeshByIndex(0u).lock();
  auto decomposed = common::MeshManager::ConvexDecomposition(
      *submesh, maxConvexHulls, resolution);

  // Decomposing a box should just produce a box
  EXPECT_EQ(1u, decomposed.size());
  common::SubMesh &boxSubmesh = decomposed[0];
  // A convex hull of a box should contain exactly 8 vertices
  EXPECT_EQ(8u, boxSubmesh.VertexCount());
  EXPECT_EQ(8u, boxSubmesh.NormalCount());
  EXPECT_EQ(36u, boxSubmesh.IndexCount());

  const common::Mesh *drillMesh = mgr->Load(
      common::testing::TestFile("data", "cordless_drill",
      "meshes", "cordless_drill.dae"));
  ASSERT_NE(nullptr, drillMesh);
  EXPECT_EQ(1u, drillMesh->SubMeshCount());
  submesh = drillMesh->SubMeshByIndex(0u).lock();
  decomposed = common::MeshManager::ConvexDecomposition(
      *submesh, maxConvexHulls, resolution);

  // A drill should be decomposed into multiple submeshes
  EXPECT_LT(1u, decomposed.size());
  EXPECT_GE(maxConvexHulls, decomposed.size());
  // Check submeshes are not empty
  for (const auto &d : decomposed)
  {
    const common::SubMesh &drillSubmesh = d;
    EXPECT_LT(3u, drillSubmesh.VertexCount());
    EXPECT_EQ(drillSubmesh.VertexCount(), drillSubmesh.NormalCount());
    EXPECT_LT(3u, drillSubmesh.IndexCount());
  }
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, IsConvex)
{
  auto *mgr = common::MeshManager::Instance();

  // A box is convex
  const common::Mesh *boxMesh = mgr->Load(
      common::testing::TestFile("data", "box.dae"));
  ASSERT_NE(nullptr, boxMesh);
  ASSERT_EQ(1u, boxMesh->SubMeshCount());
  auto boxSubmesh = boxMesh->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, boxSubmesh);
  EXPECT_TRUE(common::MeshManager::IsConvex(*boxSubmesh));
  // Mesh vertices have single precision
  EXPECT_TRUE(common::MeshManager::IsConvex(*boxSubmesh, 1e-6));
  EXPECT_TRUE(common::MeshManager::IsConvex(*boxMesh));

  // A drill is not convex
  const common::Mesh *drillMesh = mgr->Load(
      common::testing::TestFile("data", "cordless_drill",
      "meshes", "cordless_drill.dae"));
  ASSERT_NE(nullptr, drillMesh);
  ASSERT_EQ(1u, drillMesh->SubMeshCount());
  auto drillSubmesh = drillMesh->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, drillSubmesh);
  EXPECT_FALSE(common::MeshManager::IsConvex(*drillSubmesh));
  EXPECT_FALSE(common::MeshManager::IsConvex(*drillMesh));
  // Unless the tolerance is absurdly large
  EXPECT_TRUE(common::MeshManager::IsConvex(*drillSubmesh, 1.0));

  // A box with a vertex pushed slightly inwards is convex within tolerance
  common::SubMesh dentedBox(*boxSubmesh);
  math::Vector3d extent = dentedBox.Max() - dentedBox.Min();
  math::Vector3d dented = dentedBox.Vertex(0u);
  dented -= (dented - dentedBox.Min() - extent / 2.0) * 1e-4;
  dentedBox.SetVertex(0u, dented);
  EXPECT_TRUE(common::MeshManager::IsConvex(dentedBox));
  EXPECT_FALSE(common::MeshManager::IsConvex(dentedBox, 1e-6));

  // Too few points to form a hull
  common::SubMesh triangle;
  triangle.AddVertex(0, 0, 0);
  triangle.AddVertex(1, 0, 0);
  triangle.AddVertex(0, 1, 0);
  EXPECT_FALSE(common::MeshManager::IsConvex(triangle));
}

/////////////////////////////////////////////////
TEST_F(MeshManager, IsConvexSubMesh)
{
  auto *mgr = common::MeshManager::Instance();
  mgr->CreateBox("box", math::Vector3d(1, 1, 1), math::Vector2d(1, 1));
  const common::Mesh *box = mgr->MeshByName("box");
  ASSERT_NE(nullptr, box);
  ASSERT_EQ(1u, box->SubMeshCount());
  auto boxSubmesh = box->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, boxSubmesh);

  // Two unit boxes forming an L shape: each submesh is convex but the mesh
  // is not
  common::Mesh *lShape = mgr->CreateMesh("l_shape");
  ASSERT_NE(nullptr, lShape);
  common::SubMesh submeshA(*boxSubmesh);
  submeshA.SetName("a");
  common::SubMesh submeshB(*boxSubmesh);
  submeshB.SetName("b");
  submeshB.Translate(math::Vector3d(1, 1, 0));
  lShape->AddSubMesh(submeshA);
  lShape->AddSubMesh(submeshB);

  EXPECT_FALSE(common::MeshManager::IsConvex(*lShape));
  EXPECT_FALSE(common::MeshManager::IsConvex(*lShape, ""));
  EXPECT_TRUE(common::MeshManager::IsConvex(*lShape, "a"));
  EXPECT_TRUE(common::MeshManager::IsConvex(*lShape, "b"));
  EXPECT_FALSE(common::MeshManager::IsConvex(*lShape, "does_not_exist"));

  // Two unit boxes side by side: the union of their volumes is convex, but
  // the faces where the boxes touch are inside the convex hull, so the mesh
  // is not considered convex. Each submesh is.
  common::Mesh *twoBoxes = mgr->CreateMesh("two_boxes");
  ASSERT_NE(nullptr, twoBoxes);
  submeshB.Translate(math::Vector3d(0, -1, 0));
  twoBoxes->AddSubMesh(submeshA);
  twoBoxes->AddSubMesh(submeshB);
  EXPECT_FALSE(common::MeshManager::IsConvex(*twoBoxes));
  EXPECT_TRUE(common::MeshManager::IsConvex(*twoBoxes, "a"));
  EXPECT_TRUE(common::MeshManager::IsConvex(*twoBoxes, "b"));

  // A single box made of two submeshes, each with half of the faces, is
  // convex
  common::Mesh *splitBox = mgr->CreateMesh("split_box");
  ASSERT_NE(nullptr, splitBox);
  common::SubMesh halfA("half_a");
  common::SubMesh halfB("half_b");
  for (unsigned int i = 0; i < boxSubmesh->VertexCount(); ++i)
  {
    halfA.AddVertex(boxSubmesh->Vertex(i));
    halfB.AddVertex(boxSubmesh->Vertex(i));
  }
  const unsigned int halfIndexCount = boxSubmesh->IndexCount() / 2u;
  for (unsigned int i = 0; i < boxSubmesh->IndexCount(); ++i)
  {
    if (i < halfIndexCount)
      halfA.AddIndex(boxSubmesh->Index(i));
    else
      halfB.AddIndex(boxSubmesh->Index(i));
  }
  splitBox->AddSubMesh(halfA);
  splitBox->AddSubMesh(halfB);
  EXPECT_TRUE(common::MeshManager::IsConvex(*splitBox));
  EXPECT_TRUE(common::MeshManager::IsConvex(*splitBox, "half_a"));
  EXPECT_TRUE(common::MeshManager::IsConvex(*splitBox, "half_b"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, ConvexDecompositionCached)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *boxMesh = mgr->Load(
      common::testing::TestFile("data", "box.dae"));
  ASSERT_NE(nullptr, boxMesh);
  const common::Mesh *drillMesh = mgr->Load(
      common::testing::TestFile("data", "cordless_drill",
      "meshes", "cordless_drill.dae"));
  ASSERT_NE(nullptr, drillMesh);

  common::ConvexDecompositionDescriptor desc;
  desc.mesh = boxMesh;
  desc.maxConvexHulls = 4u;
  desc.voxelResolution = 1000u;

  const common::Mesh *decomposed = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, decomposed);
  EXPECT_NE(boxMesh, decomposed);

  // The decomposed mesh is owned by the mesh manager
  EXPECT_FALSE(decomposed->Name().empty());
  EXPECT_TRUE(mgr->HasMesh(decomposed->Name()));
  EXPECT_EQ(decomposed, mgr->MeshByName(decomposed->Name()));

  // Decomposing a box should just produce a box
  ASSERT_EQ(1u, decomposed->SubMeshCount());
  auto boxSubmesh = decomposed->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, boxSubmesh);
  EXPECT_EQ(8u, boxSubmesh->VertexCount());
  EXPECT_EQ(8u, boxSubmesh->NormalCount());
  EXPECT_EQ(36u, boxSubmesh->IndexCount());

  // Decomposing again with the same parameters returns the cached mesh
  EXPECT_EQ(decomposed, mgr->ConvexDecomposition(desc));

  // Different parameters produce a different mesh
  desc.maxConvexHulls = 1u;
  const common::Mesh *hull = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, hull);
  EXPECT_NE(decomposed, hull);
  EXPECT_NE(decomposed->Name(), hull->Name());
  EXPECT_EQ(1u, hull->SubMeshCount());
  EXPECT_EQ(hull, mgr->ConvexDecomposition(desc));

  desc.voxelResolution = 2000u;
  const common::Mesh *hullHighRes = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, hullHighRes);
  EXPECT_NE(hull, hullHighRes);
  EXPECT_NE(hull->Name(), hullHighRes->Name());

  // A drill is decomposed into multiple hulls
  desc.mesh = drillMesh;
  desc.maxConvexHulls = 4u;
  const common::Mesh *drill = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, drill);
  EXPECT_LT(1u, drill->SubMeshCount());
  EXPECT_GE(desc.maxConvexHulls, drill->SubMeshCount());
  for (unsigned int i = 0; i < drill->SubMeshCount(); ++i)
  {
    auto submesh = drill->SubMeshByIndex(i).lock();
    ASSERT_NE(nullptr, submesh);
    EXPECT_LT(3u, submesh->VertexCount());
    EXPECT_EQ(submesh->VertexCount(), submesh->NormalCount());
    EXPECT_LT(3u, submesh->IndexCount());
  }
  EXPECT_EQ(drill, mgr->ConvexDecomposition(desc));

  // A null mesh can not be decomposed
  desc.mesh = nullptr;
  EXPECT_EQ(nullptr, mgr->ConvexDecomposition(desc));

  // A submesh that does not exist can not be decomposed
  desc.mesh = boxMesh;
  desc.submesh = "does_not_exist";
  EXPECT_EQ(nullptr, mgr->ConvexDecomposition(desc));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, ConvexDecompositionAssumeConvex)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *boxMesh = mgr->Load(
      common::testing::TestFile("data", "box.dae"));
  ASSERT_NE(nullptr, boxMesh);
  const common::Mesh *drillMesh = mgr->Load(
      common::testing::TestFile("data", "cordless_drill",
      "meshes", "cordless_drill.dae"));
  ASSERT_NE(nullptr, drillMesh);

  common::ConvexDecompositionDescriptor desc;
  desc.mesh = boxMesh;
  desc.assumeConvex = true;

  // The convex hull of a box is a box
  const common::Mesh *boxHull = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, boxHull);
  EXPECT_NE(boxMesh, boxHull);
  EXPECT_EQ(boxHull, mgr->MeshByName(boxHull->Name()));
  ASSERT_EQ(1u, boxHull->SubMeshCount());
  auto boxSubmesh = boxHull->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, boxSubmesh);
  EXPECT_EQ(8u, boxSubmesh->VertexCount());
  EXPECT_EQ(8u, boxSubmesh->NormalCount());
  EXPECT_EQ(36u, boxSubmesh->IndexCount());
  EXPECT_TRUE(common::MeshManager::IsConvex(*boxSubmesh));
  math::Vector3d center, min, max, hullCenter, hullMin, hullMax;
  boxMesh->AABB(center, min, max);
  boxHull->AABB(hullCenter, hullMin, hullMax);
  EXPECT_EQ(min, hullMin);
  EXPECT_EQ(max, hullMax);

  // The cached mesh is returned, and is different from the convex
  // decomposition cache
  EXPECT_EQ(boxHull, mgr->ConvexDecomposition(desc));
  desc.assumeConvex = false;
  desc.maxConvexHulls = 1u;
  desc.voxelResolution = 1000u;
  const common::Mesh *boxDecomposed = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, boxDecomposed);
  EXPECT_NE(boxHull, boxDecomposed);
  EXPECT_NE(boxHull->Name(), boxDecomposed->Name());

  // The convex hull of a drill is a single convex submesh enclosing it
  desc.mesh = drillMesh;
  desc.assumeConvex = true;
  const common::Mesh *drillHull = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, drillHull);
  ASSERT_EQ(1u, drillHull->SubMeshCount());
  auto drillSubmesh = drillHull->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, drillSubmesh);
  EXPECT_LT(3u, drillSubmesh->VertexCount());
  EXPECT_GT(drillMesh->SubMeshByIndex(0u).lock()->VertexCount(),
      drillSubmesh->VertexCount());
  EXPECT_EQ(drillSubmesh->VertexCount(), drillSubmesh->NormalCount());
  EXPECT_TRUE(common::MeshManager::IsConvex(*drillSubmesh));
  drillMesh->AABB(center, min, max);
  drillHull->AABB(hullCenter, hullMin, hullMax);
  EXPECT_EQ(min, hullMin);
  EXPECT_EQ(max, hullMax);
}

/////////////////////////////////////////////////
TEST_F(MeshManager, ConvexDecompositionSubMesh)
{
  auto *mgr = common::MeshManager::Instance();
  mgr->CreateBox("box", math::Vector3d(1, 1, 1), math::Vector2d(1, 1));
  const common::Mesh *box = mgr->MeshByName("box");
  ASSERT_NE(nullptr, box);
  ASSERT_EQ(1u, box->SubMeshCount());
  auto boxSubmesh = box->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, boxSubmesh);

  // Create a mesh with two unit box submeshes, 5m apart along x
  common::Mesh *twoBoxes = mgr->CreateMesh("two_boxes");
  ASSERT_NE(nullptr, twoBoxes);
  common::SubMesh submeshA(*boxSubmesh);
  submeshA.SetName("a");
  common::SubMesh submeshB(*boxSubmesh);
  submeshB.SetName("b");
  submeshB.Translate(math::Vector3d(5, 0, 0));
  twoBoxes->AddSubMesh(submeshA);
  twoBoxes->AddSubMesh(submeshB);
  ASSERT_EQ(2u, twoBoxes->SubMeshCount());

  common::ConvexDecompositionDescriptor desc;
  desc.mesh = twoBoxes;
  desc.maxConvexHulls = 4u;
  desc.voxelResolution = 10000u;

  math::Vector3d center, min, max;

  // No submesh specified: all submeshes are merged and decomposed together
  const common::Mesh *decomposed = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, decomposed);
  EXPECT_LE(1u, decomposed->SubMeshCount());
  EXPECT_GE(desc.maxConvexHulls, decomposed->SubMeshCount());
  decomposed->AABB(center, min, max);
  EXPECT_NEAR(-0.5, min.X(), 0.1);
  EXPECT_NEAR(5.5, max.X(), 0.1);

  // Decompose submesh "b" only
  desc.submesh = "b";
  const common::Mesh *decomposedB = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, decomposedB);
  EXPECT_NE(decomposed, decomposedB);
  EXPECT_EQ(1u, decomposedB->SubMeshCount());
  decomposedB->AABB(center, min, max);
  EXPECT_NEAR(4.5, min.X(), 0.1);
  EXPECT_NEAR(5.5, max.X(), 0.1);

  // Center submesh "b" before decomposing it
  desc.centerSubmesh = true;
  const common::Mesh *decomposedBCentered = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, decomposedBCentered);
  EXPECT_NE(decomposedB, decomposedBCentered);
  EXPECT_EQ(1u, decomposedBCentered->SubMeshCount());
  decomposedBCentered->AABB(center, min, max);
  EXPECT_NEAR(-0.5, min.X(), 0.1);
  EXPECT_NEAR(0.5, max.X(), 0.1);

  // Same with the convex hull of the submesh
  desc.assumeConvex = true;
  const common::Mesh *hullBCentered = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, hullBCentered);
  EXPECT_NE(decomposedBCentered, hullBCentered);
  EXPECT_EQ(1u, hullBCentered->SubMeshCount());
  hullBCentered->AABB(center, min, max);
  EXPECT_EQ(math::Vector3d(-0.5, -0.5, -0.5), min);
  EXPECT_EQ(math::Vector3d(0.5, 0.5, 0.5), max);

  desc.centerSubmesh = false;
  const common::Mesh *hullB = mgr->ConvexDecomposition(desc);
  ASSERT_NE(nullptr, hullB);
  EXPECT_NE(hullBCentered, hullB);
  hullB->AABB(center, min, max);
  EXPECT_EQ(math::Vector3d(4.5, -0.5, -0.5), min);
  EXPECT_EQ(math::Vector3d(5.5, 0.5, 0.5), max);

  // Centering the submesh for decomposition does not modify the input mesh
  auto inputSubmeshB = twoBoxes->SubMeshByName("b").lock();
  ASSERT_NE(nullptr, inputSubmeshB);
  EXPECT_EQ(math::Vector3d(4.5, -0.5, -0.5), inputSubmeshB->Min());
  EXPECT_EQ(math::Vector3d(5.5, 0.5, 0.5), inputSubmeshB->Max());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, MergeSubMeshes)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
        "multiple_texture_coordinates_triangle.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(2u, mesh->SubMeshCount());
  auto submesh = mesh->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, submesh);
  EXPECT_EQ(3u, submesh->VertexCount());
  EXPECT_EQ(3u, submesh->NormalCount());
  EXPECT_EQ(3u, submesh->IndexCount());
  EXPECT_EQ(2u, submesh->TexCoordSetCount());
  EXPECT_EQ(3u, submesh->TexCoordCountBySet(0));
  EXPECT_EQ(3u, submesh->TexCoordCountBySet(1));
  auto submeshB = mesh->SubMeshByIndex(1u).lock();
  ASSERT_NE(nullptr, submeshB);
  EXPECT_EQ(3u, submeshB->VertexCount());
  EXPECT_EQ(3u, submeshB->NormalCount());
  EXPECT_EQ(3u, submeshB->IndexCount());
  EXPECT_EQ(3u, submeshB->TexCoordSetCount());
  EXPECT_EQ(3u, submeshB->TexCoordCountBySet(0));
  EXPECT_EQ(3u, submeshB->TexCoordCountBySet(1));
  EXPECT_EQ(3u, submeshB->TexCoordCountBySet(2));

  // merge all submeshes into one
  auto merged = common::MeshManager::MergeSubMeshes(*mesh);
  ASSERT_NE(nullptr, merged);
  EXPECT_FALSE(merged->Name().empty());
  EXPECT_EQ(1u, merged->SubMeshCount());
  auto mergedSubmesh = merged->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, mergedSubmesh);
  EXPECT_FALSE(mergedSubmesh->Name().empty());

  // Verify vertice, normals, indice, and texcoord values in the
  // final merged submesh
  EXPECT_EQ(6u, mergedSubmesh->VertexCount());
  EXPECT_EQ(6u, mergedSubmesh->NormalCount());
  EXPECT_EQ(6u, mergedSubmesh->IndexCount());
  EXPECT_EQ(3u, mergedSubmesh->TexCoordSetCount());
  EXPECT_EQ(6u, mergedSubmesh->TexCoordCountBySet(0));
  EXPECT_EQ(6u, mergedSubmesh->TexCoordCountBySet(1));
  EXPECT_EQ(6u, mergedSubmesh->TexCoordCountBySet(2));

  EXPECT_EQ(math::Vector3d(0, 0, 0), mergedSubmesh->Vertex(0u));
  EXPECT_EQ(math::Vector3d(10, 0, 0), mergedSubmesh->Vertex(1u));
  EXPECT_EQ(math::Vector3d(10, 10, 0), mergedSubmesh->Vertex(2u));
  EXPECT_EQ(math::Vector3d(10, 0, 0), mergedSubmesh->Vertex(3u));
  EXPECT_EQ(math::Vector3d(20, 0, 0), mergedSubmesh->Vertex(4u));
  EXPECT_EQ(math::Vector3d(20, 10, 0), mergedSubmesh->Vertex(5u));

  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(2u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(3u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(4u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), mergedSubmesh->Normal(5u));

  EXPECT_EQ(0, mergedSubmesh->Index(0u));
  EXPECT_EQ(1, mergedSubmesh->Index(1u));
  EXPECT_EQ(2, mergedSubmesh->Index(2u));
  EXPECT_EQ(3, mergedSubmesh->Index(3u));
  EXPECT_EQ(4, mergedSubmesh->Index(4u));
  EXPECT_EQ(5, mergedSubmesh->Index(5u));

  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(0u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(1u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(2u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(3u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(4u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(5u, 0u));

  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(0u, 1u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(1u, 1u));
  EXPECT_EQ(math::Vector2d(0, 1), mergedSubmesh->TexCoordBySet(2u, 1u));
  EXPECT_EQ(math::Vector2d(0, 0.5), mergedSubmesh->TexCoordBySet(3u, 1u));
  EXPECT_EQ(math::Vector2d(0, 0.4), mergedSubmesh->TexCoordBySet(4u, 1u));
  EXPECT_EQ(math::Vector2d(0, 0.3), mergedSubmesh->TexCoordBySet(5u, 1u));

  EXPECT_EQ(math::Vector2d(0, 0), mergedSubmesh->TexCoordBySet(0u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0), mergedSubmesh->TexCoordBySet(1u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0), mergedSubmesh->TexCoordBySet(2u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0.8), mergedSubmesh->TexCoordBySet(3u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0.7), mergedSubmesh->TexCoordBySet(4u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0.6), mergedSubmesh->TexCoordBySet(5u, 2u));
}

/////////////////////////////////////////////////
TEST_F(MeshManager, CreateMesh)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshName = "test_create_mesh";

  // Pre-condition
  EXPECT_FALSE(mgr->HasMesh(meshName));
  EXPECT_EQ(nullptr, mgr->MeshByName(meshName));

  // Create the mesh
  common::Mesh *mutableMesh = mgr->CreateMesh(meshName);
  ASSERT_NE(nullptr, mutableMesh);
  EXPECT_EQ(meshName, mutableMesh->Name());

  // Fetch the newly created mesh
  const common::Mesh *cachedMesh = mgr->MeshByName(meshName);
  ASSERT_NE(nullptr, cachedMesh);
  EXPECT_EQ(mutableMesh, cachedMesh);
  EXPECT_TRUE(mgr->HasMesh(meshName));

  // Attempt to create the same mesh again should return nullptr safely
  common::Mesh *duplicateMesh = mgr->CreateMesh(meshName);
  EXPECT_EQ(nullptr, duplicateMesh);

  // Verify original mesh is intact
  const common::Mesh *verifyMesh = mgr->MeshByName(meshName);
  EXPECT_NE(nullptr, verifyMesh);
  EXPECT_EQ(meshName, verifyMesh->Name());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBox)
{
  auto *mgr = common::MeshManager::Instance();
  std::string filename = common::testing::TestFile("data", "box.dae");
  const common::Mesh *mesh = mgr->Load(filename);
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(filename, mesh->Name());
  EXPECT_EQ(gz::math::Vector3d(1, 1, 1), mesh->Max());
  EXPECT_EQ(gz::math::Vector3d(-1, -1, -1), mesh->Min());
  // 36 vertices, 24 unique, 12 shared.
  EXPECT_EQ(24u, mesh->VertexCount());
  EXPECT_EQ(24u, mesh->NormalCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(0u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  // Make sure we can read a submesh name
  EXPECT_STREQ("Cube", mesh->SubMeshByIndex(0).lock()->Name().c_str());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, ShareVertices)
{
  auto *mgr = common::MeshManager::Instance();
  std::string filename = common::testing::TestFile("data", "box.dae");
  const common::Mesh *mesh = mgr->Load(filename);

  // check number of shared vertices
  std::set<unsigned int> uniqueIndices;
  int shared = 0;
  for (unsigned int i = 0; i < mesh->SubMeshCount(); ++i)
  {
    const std::shared_ptr<common::SubMesh> subMesh =
      mesh->SubMeshByIndex(i).lock();
    for (unsigned int j = 0; j < subMesh->IndexCount(); ++j)
    {
      if (uniqueIndices.find(subMesh->Index(j)) == uniqueIndices.end())
      {
        uniqueIndices.insert(subMesh->Index(j));
      }
      else
      {
        shared++;
      }
    }
  }
  EXPECT_EQ(shared, 12);
  EXPECT_EQ(uniqueIndices.size(), 24u);

  // check all vertices are unique
  for (unsigned int i = 0; i < mesh->SubMeshCount(); ++i)
  {
    const std::shared_ptr<common::SubMesh> subMesh =
      mesh->SubMeshByIndex(i).lock();
    for (unsigned int j = 0; j < subMesh->VertexCount(); ++j)
    {
      gz::math::Vector3d v = subMesh->Vertex(j);
      gz::math::Vector3d n = subMesh->Normal(j);

      // Verify there is no other vertex with the same position AND normal
      for (unsigned int k = j+1; k < subMesh->VertexCount(); ++k)
      {
        if (v == subMesh->Vertex(k))
        {
          EXPECT_TRUE(n != subMesh->Normal(k));
        }
      }
    }
  }
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadZeroCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "zero_count.dae"));
  ASSERT_TRUE(mesh);
  if (!this->forceAssimpEnv)
  {
#ifndef _WIN32
    // Expect no errors about missing values
    common::Console::Root().RawLogger().flush();
    std::string log = LogContent();
    EXPECT_EQ(log.find("Loading what we can..."), std::string::npos);
    EXPECT_EQ(log.find("Vertex source missing float_array"), std::string::npos);
    EXPECT_EQ(log.find("Normal source missing float_array"), std::string::npos);
    // Expect the logs to contain information
    EXPECT_NE(log.find("Triangle input has a count of zero"),
        std::string::npos);
    EXPECT_NE(log.find("Vertex source has a float_array with a count of zero"),
        std::string::npos);
    EXPECT_NE(log.find("Normal source has a float_array with a count of zero"),
        std::string::npos);
#endif
  }
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, Material)
{
  auto *mgr = common::MeshManager::Instance();
  std::string filename = common::testing::TestFile("data", "box.dae");
  const common::Mesh *mesh = mgr->Load(filename);
  ASSERT_TRUE(mesh);

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat != nullptr);

  // Make sure we read the specular value
  EXPECT_EQ(math::Color(0.0, 0.0, 0.0, 1.0), mat->Ambient());
  EXPECT_EQ(math::Color(0.64f, 0.64f, 0.64f, 1.0f), mat->Diffuse());
  EXPECT_EQ(math::Color(0.5, 0.5, 0.5, 1.0), mat->Specular());
  EXPECT_EQ(math::Color(0.0, 0.0, 0.0, 1.0), mat->Emissive());
  EXPECT_DOUBLE_EQ(50.0, mat->Shininess());
  // transparent: opaque="A_ONE", color=[1 1 1 1]
  // transparency: 1.0
  // resulting transparency value = (1 - color.a * transparency)
  EXPECT_DOUBLE_EQ(0.0, mat->Transparency());
  double srcFactor = -1;
  double dstFactor = -1;
  mat->BlendFactors(srcFactor, dstFactor);
  EXPECT_DOUBLE_EQ(1.0, srcFactor);
  EXPECT_DOUBLE_EQ(0.0, dstFactor);

  const common::Mesh *meshOpaque = mgr->Load(
      common::testing::TestFile("data", "box_opaque.dae"));
  ASSERT_TRUE(meshOpaque);

  EXPECT_EQ(meshOpaque->MaterialCount(), 1u);

  common::MaterialPtr matOpaque = meshOpaque->MaterialByIndex(0u);
  ASSERT_TRUE(matOpaque != nullptr);

  // Make sure we read the specular value
  EXPECT_EQ(math::Color(0.0, 0.0, 0.0, 1.0), matOpaque->Ambient());
  EXPECT_EQ(math::Color(0.64f, 0.64f, 0.64f, 1.0f), matOpaque->Diffuse());
  EXPECT_EQ(math::Color(0.5, 0.5, 0.5, 1.0), matOpaque->Specular());
  EXPECT_EQ(math::Color(0.0, 0.0, 0.0, 1.0), matOpaque->Emissive());
  EXPECT_DOUBLE_EQ(50.0, matOpaque->Shininess());
  // transparent: opaque="A_ONE", color=[1 1 1 1]
  // transparency: not specified, defaults to 1.0
  // resulting transparency value = (1 - color.a * transparency)
  EXPECT_DOUBLE_EQ(0.0, matOpaque->Transparency());
  srcFactor = -1;
  dstFactor = -1;
  matOpaque->BlendFactors(srcFactor, dstFactor);
  EXPECT_DOUBLE_EQ(1.0, srcFactor);
  EXPECT_DOUBLE_EQ(0.0, dstFactor);
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, TexCoordSets)
{
  auto *mgr = common::MeshManager::Instance();
  // This triangle mesh has multiple uv sets and vertices separated by
  // line breaks
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
        "multiple_texture_coordinates_triangle.dae"));
  ASSERT_TRUE(mesh);

  EXPECT_EQ(6u, mesh->VertexCount());
  EXPECT_EQ(6u, mesh->NormalCount());
  EXPECT_EQ(6u, mesh->IndexCount());
  EXPECT_EQ(6u, mesh->TexCoordCount());
  EXPECT_EQ(2u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->MaterialCount());

  auto sm = mesh->SubMeshByIndex(0u);
  auto subMesh = sm.lock();
  EXPECT_NE(nullptr, subMesh);
  EXPECT_EQ(math::Vector3d(0, 0, 0), subMesh->Vertex(0u));
  EXPECT_EQ(math::Vector3d(10, 0, 0), subMesh->Vertex(1u));
  EXPECT_EQ(math::Vector3d(10, 10, 0), subMesh->Vertex(2u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(2u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(1u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(2u));

  auto smb = mesh->SubMeshByIndex(1u);
  auto subMeshB = smb.lock();
  EXPECT_NE(nullptr, subMeshB);
  EXPECT_EQ(math::Vector3d(10, 0, 0), subMeshB->Vertex(0u));
  EXPECT_EQ(math::Vector3d(20, 0, 0), subMeshB->Vertex(1u));
  EXPECT_EQ(math::Vector3d(20, 10, 0), subMeshB->Vertex(2u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(2u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(1u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(2u));

  EXPECT_TRUE(subMeshB->HasTexCoord(0u));
  EXPECT_TRUE(subMeshB->HasTexCoord(1u));
  EXPECT_TRUE(subMeshB->HasTexCoord(2u));
  EXPECT_FALSE(subMeshB->HasTexCoord(3u));

  // test texture coordinate set API
  EXPECT_EQ(3u, subMeshB->TexCoordSetCount());
  EXPECT_EQ(3u, subMeshB->TexCoordCountBySet(0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoordBySet(0u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoordBySet(1u, 0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoordBySet(2u, 0u));

  EXPECT_TRUE(subMeshB->HasTexCoordBySet(0u, 0u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(1u, 0u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(2u, 0u));
  EXPECT_FALSE(subMeshB->HasTexCoordBySet(3u, 0u));

  EXPECT_EQ(3u, subMeshB->TexCoordCountBySet(1u));
  EXPECT_EQ(math::Vector2d(0, 0.5), subMeshB->TexCoordBySet(0u, 1u));
  EXPECT_EQ(math::Vector2d(0, 0.4), subMeshB->TexCoordBySet(1u, 1u));
  EXPECT_EQ(math::Vector2d(0, 0.3), subMeshB->TexCoordBySet(2u, 1u));

  EXPECT_TRUE(subMeshB->HasTexCoordBySet(0u, 1u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(1u, 1u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(2u, 1u));
  EXPECT_FALSE(subMeshB->HasTexCoordBySet(3u, 1u));

  EXPECT_EQ(3u, subMeshB->TexCoordCountBySet(2u));
  EXPECT_EQ(math::Vector2d(0, 0.8), subMeshB->TexCoordBySet(0u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0.7), subMeshB->TexCoordBySet(1u, 2u));
  EXPECT_EQ(math::Vector2d(0, 0.6), subMeshB->TexCoordBySet(2u, 2u));

  EXPECT_TRUE(subMeshB->HasTexCoordBySet(0u, 2u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(1u, 2u));
  EXPECT_TRUE(subMeshB->HasTexCoordBySet(2u, 2u));
  EXPECT_FALSE(subMeshB->HasTexCoordBySet(3u, 2u));

  subMeshB->SetTexCoordBySet(2u, math::Vector2d(0.1, 0.2), 1u);
  EXPECT_EQ(math::Vector2d(0.1, 0.2), subMeshB->TexCoordBySet(2u, 1u));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxWithAnimationOutsideSkeleton)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
        "box_with_animation_outside_skeleton.dae"));

  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());
  EXPECT_LT(0u, mesh->TexCoordCount());
  common::SkeletonPtr skeleton = mesh->MeshSkeleton();
  ASSERT_EQ(1u, skeleton->AnimationCount());
  common::SkeletonAnimation *anim = skeleton->Animation(0);
  EXPECT_EQ(1u, anim->NodeCount());
  EXPECT_TRUE(anim->HasNode("Armature"));
  auto nodeAnimation = anim->NodeAnimationByName("Armature");
  EXPECT_NE(nullptr, nodeAnimation);
  EXPECT_EQ("Armature", nodeAnimation->Name());
  auto poseStart = anim->PoseAt(0.04166662);
  math::Matrix4d expectedTrans = math::Matrix4d(
      1, 0, 0, 1,
      0, 1, 0, -1,
      0, 0, 1, 0,
      0, 0, 0, 1);
  EXPECT_EQ(expectedTrans, poseStart.at("Armature"));
  auto poseEnd = anim->PoseAt(1.666666);
  expectedTrans = math::Matrix4d(
        1, 0, 0, 2,
        0, 1, 0, -1,
        0, 0, 1, 0,
        0, 0, 0, 1);
  EXPECT_EQ(expectedTrans, poseEnd.at("Armature"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxInstControllerWithoutSkeleton)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
        "box_inst_controller_without_skeleton.dae"));

  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(24u, mesh->VertexCount());
    EXPECT_EQ(24u, mesh->TexCoordCount());
  }
  else
  {
    EXPECT_EQ(35u, mesh->VertexCount());
    EXPECT_EQ(35u, mesh->TexCoordCount());
  }
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());
  common::SkeletonPtr skeleton = mesh->MeshSkeleton();
  EXPECT_LT(0u, skeleton->NodeCount());
  EXPECT_NE(nullptr, skeleton->NodeById("Armature_Bone"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxMultipleInstControllers)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_multiple_inst_controllers.dae"));

  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(48u, mesh->VertexCount());
    EXPECT_EQ(48u, mesh->TexCoordCount());
  }
  else
  {
    EXPECT_EQ(70u, mesh->VertexCount());
    EXPECT_EQ(70u, mesh->TexCoordCount());
  }
  EXPECT_EQ(72u, mesh->IndexCount());
  EXPECT_EQ(2u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  std::shared_ptr<common::SubMesh> submesh = mesh->SubMeshByIndex(0).lock();
  std::shared_ptr<common::SubMesh> submesh2 = mesh->SubMeshByIndex(1).lock();
  EXPECT_EQ(36u, submesh->IndexCount());
  EXPECT_EQ(36u, submesh2->IndexCount());
  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(24u, submesh->VertexCount());
    EXPECT_EQ(24u, submesh2->VertexCount());
    EXPECT_EQ(24u, submesh->TexCoordCount());
    EXPECT_EQ(24u, submesh2->TexCoordCount());
  }
  else
  {
    EXPECT_EQ(35u, submesh->VertexCount());
    EXPECT_EQ(35u, submesh2->VertexCount());
    EXPECT_EQ(35u, submesh->TexCoordCount());
    EXPECT_EQ(35u, submesh2->TexCoordCount());
  }

  common::SkeletonPtr skeleton = mesh->MeshSkeleton();
  EXPECT_NE(nullptr, skeleton->NodeById("Armature_Bone"));
  EXPECT_NE(nullptr, skeleton->NodeById("Armature_Bone2"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxNestedAnimation)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_nested_animation.dae"));

  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(24u, mesh->VertexCount());
    EXPECT_EQ(24u, mesh->TexCoordCount());
  }
  else
  {
    EXPECT_EQ(35u, mesh->VertexCount());
    EXPECT_EQ(35u, mesh->TexCoordCount());
  }
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());
  common::SkeletonPtr skeleton = mesh->MeshSkeleton();
  ASSERT_EQ(1u, mesh->MeshSkeleton()->AnimationCount());
  common::SkeletonAnimation *anim = skeleton->Animation(0);
  EXPECT_EQ(anim->Name(), "Armature");
  EXPECT_EQ(1u, anim->NodeCount());
  EXPECT_TRUE(anim->HasNode("Bone"));
  auto nodeAnimation = anim->NodeAnimationByName("Bone");
  EXPECT_NE(nullptr, nodeAnimation);
  EXPECT_EQ("Bone", nodeAnimation->Name());
  auto poseStart = anim->PoseAt(0);
  math::Matrix4d expectedTrans = math::Matrix4d(
      1, 0, 0, 1,
      0, 1, 0, -1,
      0, 0, 1, 0,
      0, 0, 0, 1);
  EXPECT_EQ(expectedTrans, poseStart.at("Bone"));
  auto poseEnd = anim->PoseAt(1.666666);
  expectedTrans = math::Matrix4d(
        1, 0, 0, 2,
        0, 1, 0, -1,
        0, 0, 1, 0,
        0, 0, 0, 1);
  EXPECT_EQ(expectedTrans, poseEnd.at("Bone"));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxWithDefaultStride)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_with_default_stride.dae"));

  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(24u, mesh->VertexCount());
    EXPECT_EQ(24u, mesh->TexCoordCount());
  }
  else
  {
    EXPECT_EQ(35u, mesh->VertexCount());
    EXPECT_EQ(35u, mesh->TexCoordCount());
  }
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxWithMultipleGeoms)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_with_multiple_geoms.dae"));

  EXPECT_EQ(72u, mesh->IndexCount());
  EXPECT_EQ(48u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->MaterialCount());
  EXPECT_EQ(48u, mesh->TexCoordCount());
  ASSERT_EQ(1u, mesh->MeshSkeleton()->AnimationCount());
  ASSERT_EQ(2u, mesh->SubMeshCount());
  EXPECT_EQ(24u, mesh->SubMeshByIndex(0).lock()->NodeAssignmentsCount());
  EXPECT_EQ(0u, mesh->SubMeshByIndex(1).lock()->NodeAssignmentsCount());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadBoxWithHierarchicalNodes)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_with_hierarchical_nodes.dae"));
  ASSERT_EQ(7u, mesh->SubMeshCount());

  // node by itself
  EXPECT_EQ("StaticCube", mesh->SubMeshByIndex(0).lock()->Name());

  // nested node with no name so it takes the parent's name instead
  EXPECT_EQ("StaticCubeParent", mesh->SubMeshByIndex(1).lock()->Name());

  // parent node containing child node with no name
  EXPECT_EQ("StaticCubeParent", mesh->SubMeshByIndex(2).lock()->Name());

  // nested node with name
  EXPECT_EQ("StaticCubeNested", mesh->SubMeshByIndex(3).lock()->Name());

  // Parent of nested node with name
  EXPECT_EQ("StaticCubeParent2", mesh->SubMeshByIndex(4).lock()->Name());

  // Nested node that does not have ancestors with a name
  EXPECT_EQ("unnamed_submesh_0", mesh->SubMeshByIndex(5).lock()->Name());
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, MergeBoxWithDoubleSkeleton)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "box_with_double_skeleton.dae"));
  std::string skeletonRootName = "Armature";
  EXPECT_TRUE(mesh->HasSkeleton());
  auto skeleton_ptr = mesh->MeshSkeleton();
  // The two skeletons have been joined and their root is the
  // animation root, called Armature
  EXPECT_EQ(skeleton_ptr->RootNode()->Name(), std::string(skeletonRootName));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadCylinderAnimatedFrom3dsMax)
{
  // TODO(anyone) This test shows that the mesh loads without crashing, but the
  // mesh animation looks deformed when loaded. That still needs to be
  // addressed.
  auto *mgr = common::MeshManager::Instance();
  std::string filename = common::testing::TestFile("data",
        "cylinder_animated_from_3ds_max.dae");
  const common::Mesh *mesh = mgr->Load(filename);
  EXPECT_EQ(filename, mesh->Name());
  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(194u, mesh->VertexCount());
    EXPECT_EQ(194u, mesh->NormalCount());
  }
  else
  {
    EXPECT_EQ(202u, mesh->VertexCount());
    EXPECT_EQ(202u, mesh->NormalCount());
  }
  EXPECT_EQ(0u, mesh->MaterialCount());
  EXPECT_EQ(852u, mesh->IndexCount());
  EXPECT_LT(0u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  auto subMesh = mesh->SubMeshByIndex(0);
  ASSERT_NE(nullptr, subMesh.lock());
  EXPECT_EQ("Cylinder01", subMesh.lock()->Name());

  EXPECT_TRUE(mesh->HasSkeleton());
  auto skeleton = mesh->MeshSkeleton();
  ASSERT_NE(nullptr, skeleton);
  ASSERT_EQ(1u, skeleton->AnimationCount());

  auto anim = skeleton->Animation(0);
  ASSERT_NE(nullptr, anim);
  EXPECT_EQ("Bone02", anim->Name());
  EXPECT_EQ(1u, anim->NodeCount());
  EXPECT_TRUE(anim->HasNode("Bone02"));
}

/////////////////////////////////////////////////
// Load animation without a name
TEST_P(MeshManagerLoad, NoAnimName)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box_with_no_animation_name.dae");

  const common::Mesh *mesh = mgr->Load(meshFilename);
  common::SkeletonPtr skeleton = mesh->MeshSkeleton();
  ASSERT_EQ(1u, skeleton->AnimationCount());
  common::SkeletonAnimation *anim = skeleton->Animation(0);
  auto animName = anim->Name();
  EXPECT_EQ(animName, "animation1");
}

/////////////////////////////////////////////////
// Checks for null root node animation and valid
// x displacement in non root node's animation.
TEST_P(MeshManagerLoad, CheckNonRootDisplacement)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(common::testing::TestFile("data",
        "walk.dae"));
  auto meshSkel =  mesh->MeshSkeleton();
  std::string rootNodeName = meshSkel->RootNode()->Name();
  common::SkeletonAnimation *skelAnim = meshSkel->Animation(0);
  common::NodeAnimation *rootNode = skelAnim->NodeAnimationByName(rootNodeName);
  EXPECT_NE(rootNode, nullptr);
  auto xDisplacement = skelAnim->XDisplacement();
  ASSERT_TRUE(xDisplacement);
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadObjBox)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename = common::testing::TestFile("data", "box.obj");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());
  EXPECT_EQ(gz::math::Vector3d(1, 1, 1), mesh->Max());
  EXPECT_EQ(gz::math::Vector3d(-1, -1, -1), mesh->Min());

  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(0u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());
  EXPECT_EQ(mesh->VertexCount(), mesh->NormalCount());

  auto sm = mesh->SubMeshByIndex(0u);
  auto subMesh = sm.lock();
  std::vector<std::vector<double>> vertexValues {
    {1, -1, -1}, {1, -1, 1}, {-1, -1, 1},
    {1, -1, -1}, {-1, -1, 1}, {-1, -1, -1},
    {1, 1, -1}, {-1, 1, -1}, {-1, 1, 1},
    {1, 1, -1}, {-1, 1, 1}, {0.999999, 1, 1},
    {1, -1, -1}, {1, 1, -1}, {0.999999, 1, 1},
    {1, -1, -1}, {0.999999, 1, 1}, {1, -1, 1},
    {1, -1, 1}, {0.999999, 1, 1}, {-1, 1, 1},
    {1, -1, 1}, {-1, 1, 1}, {-1, -1, 1},
    {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1},
    {-1, -1, 1}, {-1, 1, -1}, {-1, -1, -1},
    {1, 1, -1}, {1, -1, -1}, {-1, -1, -1},
    {1, 1, -1}, {-1, -1, -1}, {-1, 1, -1}
  };

  EXPECT_EQ(mesh->IndexCount(), vertexValues.size());
  for (unsigned int i = 0; i < mesh->IndexCount(); ++i)
  {
    math::Vector3d vectorCoord(
      vertexValues[i][0], vertexValues[i][1], vertexValues[i][2]);
    EXPECT_EQ(subMesh->Vertex(subMesh->Index(i)), vectorCoord);
  }

  // Make sure we can read the submesh name
  EXPECT_STREQ("Cube_Cube.001", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());

  // Make sure we read the material color values
  EXPECT_EQ(mat->Ambient(), math::Color(0.0, 0.0, 0.0, 1.0));
  EXPECT_EQ(mat->Diffuse(), math::Color(0.512f, 0.512f, 0.512f, 1.0f));
  EXPECT_EQ(mat->Specular(), math::Color(0.25, 0.25, 0.25, 1.0));
  EXPECT_DOUBLE_EQ(mat->Transparency(), 0.0);
}

/////////////////////////////////////////////////
// This tests opening an OBJ file that has PBR fields
TEST_P(MeshManagerLoad, PBR)
{
  auto *mgr = common::MeshManager::Instance();

  // load obj file exported by 3ds max that has pbr extension
  {
    std::string meshFilename =
      common::testing::TestFile("data", "cube_pbr.obj");

    const common::Mesh *mesh = mgr->Load(meshFilename);
    EXPECT_NE(nullptr, mesh);
    // Expect warnings about the OBJ/PBR combination
    common::Console::Root().RawLogger().flush();
    std::string log = LogContent();
    if (this->forceAssimpEnv)
    {
      EXPECT_NE(log.find(
        "OBJ file with PBR materials detected"), std::string::npos);
    }
    const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
    ASSERT_TRUE(mat.get());

    EXPECT_EQ(math::Color(0.0f, 0.0f, 0.0f, 1.0f), mat->Ambient());
    EXPECT_EQ(math::Color(0.5f, 0.5f, 0.5f, 1.0f), mat->Diffuse());
    EXPECT_EQ(math::Color(1.0f, 1.0f, 1.0f, 1.0f), mat->Specular());
    EXPECT_DOUBLE_EQ(0.0, mat->Transparency());
    EXPECT_NE(std::string::npos,
        mat->TextureImage().find("LightDome_Albedo.png"));
    const common::Pbr *pbr = mat->PbrMaterial();
    EXPECT_DOUBLE_EQ(0, pbr->Roughness());
    EXPECT_DOUBLE_EQ(0, pbr->Metalness());
    EXPECT_EQ(common::testing::TestFile("data", "LightDome_Metalness.png"),
        pbr->MetalnessMap());
    EXPECT_EQ(common::testing::TestFile("data", "LightDome_Roughness.png"),
        pbr->RoughnessMap());
    EXPECT_EQ(common::testing::TestFile("data", "LightDome_Normal.png"),
        pbr->NormalMap());
    mgr->RemoveAll();
  }

  // load obj file exported by blender - it shoves pbr maps into
  // existing fields
  {
    // Ensure that the previous logs were cleared
    common::Console::Root().RawLogger().flush();
    std::string log = LogContent();
    size_t prevLogSize = log.size();
    if (this->forceAssimpEnv)
    {
      EXPECT_EQ(log.find(
        "OBJ file with PBR materials detected", prevLogSize),
        std::string::npos);
    }

    std::string meshFilename =
      common::testing::TestFile("data", "blender_pbr.obj");

    const common::Mesh *mesh = mgr->Load(meshFilename);
    EXPECT_NE(nullptr, mesh);

    // Expect warnings about the OBJ/PBR combination
    common::Console::Root().RawLogger().flush();
    log = LogContent();
    if (this->forceAssimpEnv)
    {
      EXPECT_NE(log.find(
        "OBJ file with PBR materials detected", prevLogSize),
        std::string::npos);
    }

    const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
    ASSERT_TRUE(mat.get());

    EXPECT_EQ(math::Color(1.0f, 1.0f, 1.0f, 1.0f), mat->Ambient());
    EXPECT_EQ(math::Color(0.8f, 0.8f, 0.8f, 1.0f), mat->Diffuse());
    EXPECT_EQ(math::Color(0.5f, 0.5f, 0.5f, 1.0f), mat->Specular());
    EXPECT_EQ(math::Color(0.0f, 0.0f, 0.0f, 1.0f), mat->Emissive());
    EXPECT_DOUBLE_EQ(0.0, mat->Transparency());
    EXPECT_NE(std::string::npos,
        mat->TextureImage().find("mesh_Diffuse.png"));
    const common::Pbr *pbr = mat->PbrMaterial();
    EXPECT_DOUBLE_EQ(0, pbr->Metalness());
    if (this->forceAssimpEnv)
    {
      EXPECT_DOUBLE_EQ(0.5, pbr->Roughness());
      // 'refl' not mapped to anything in AssimpLoader
      // `map_Ns` not mapped to anything in AssimpLoader
    }
    else
    {
      EXPECT_DOUBLE_EQ(0.0, pbr->Roughness());
      EXPECT_EQ(common::testing::TestFile("data", "mesh_Rough.png"),
          pbr->RoughnessMap());  // map_Ns
      EXPECT_EQ(common::testing::TestFile("data", "mesh_Metal.png"),
          pbr->MetalnessMap());  // refl
    }
    EXPECT_EQ(common::testing::TestFile("data", "mesh_Normal.png"),
        pbr->NormalMap());
  }
}

/////////////////////////////////////////////////
// This tests opening an OBJ file that has an invalid material reference
TEST_P(MeshManagerLoad, ObjInvalidMaterial)
{
  auto *mgr = common::MeshManager::Instance();

  std::string meshFilename =
    common::testing::TestFile("data", "invalid_material.obj");

  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_TRUE(mesh != nullptr);
}

/////////////////////////////////////////////////
// Open a non existing file
TEST_F(MeshManager, NonExistingMesh)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "non_existing_mesh.glb");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(mesh, nullptr);
}

/////////////////////////////////////////////////
// This test opens a FBX file
TEST_F(MeshManager, LoadFbxBox)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box.fbx");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());
  EXPECT_EQ(math::Vector3d(100, 100, 100), mesh->Max());
  EXPECT_EQ(math::Vector3d(-100, -100, -100), mesh->Min());

  EXPECT_EQ(24u, mesh->VertexCount());
  EXPECT_EQ(24u, mesh->NormalCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(24u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  // Make sure we can read the submesh name
  EXPECT_STREQ("Cube", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());

  // Make sure we read the material color values
  EXPECT_EQ(mat->Ambient(), math::Color(0.0f, 0.0f, 0.0f, 1.0f));
  EXPECT_EQ(mat->Diffuse(), math::Color(0.8f, 0.8f, 0.8f, 1.0f));
  EXPECT_EQ(mat->Specular(), math::Color(0.8f, 0.8f, 0.8f, 1.0f));
  EXPECT_DOUBLE_EQ(mat->Transparency(), 0.0);
}

/////////////////////////////////////////////////
// This test opens a Ply file
TEST_F(MeshManager, LoadPlyBox)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box.ply");
  const common::Mesh *mesh = mgr->Load(meshFilename);
  ASSERT_NE(nullptr, mesh);

  // Blender default cube, 2m x 2m x 2m, centered in origin
  EXPECT_EQ(meshFilename, mesh->Name());
  EXPECT_EQ(math::Vector3d(1, 1, 1), mesh->Max());
  EXPECT_EQ(math::Vector3d(-1, -1, -1), mesh->Min());

  // Check box.ply, 14 vertices because of format quirks and UV mapping
  EXPECT_EQ(14u, mesh->VertexCount());
  EXPECT_EQ(14u, mesh->NormalCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(14u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());

  // Don't test materials since ply has no material information
}

/////////////////////////////////////////////////
// This test opens a GLB file
TEST_F(MeshManager, LoadGlTF2Box)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box.glb");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());
  EXPECT_EQ(math::Vector3d(1, 1, 1), mesh->Max());
  EXPECT_EQ(math::Vector3d(-1, -1, -1), mesh->Min());

  EXPECT_EQ(24u, mesh->VertexCount());
  EXPECT_EQ(24u, mesh->NormalCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(24u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  // Make sure we can read the submesh name
  EXPECT_STREQ("Cube", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());

  // Make sure we read the material color values
  EXPECT_EQ(mat->Ambient(), math::Color(0.4f, 0.4f, 0.4f, 1.0f));
  EXPECT_EQ(mat->Diffuse(), math::Color(0.8f, 0.8f, 0.8f, 1.0f));
  EXPECT_EQ(mat->Specular(), math::Color(0.0f, 0.0f, 0.0f, 1.0f));
  EXPECT_DOUBLE_EQ(mat->Transparency(), 0.0);
}

/////////////////////////////////////////////////
// Open a gltf mesh with transmission extension
TEST_F(MeshManager, LoadGlTF2BoxTransmission)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box_transmission.glb");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());

  // Make sure we can read the submesh name
  EXPECT_STREQ("Cube", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());
  // transmission currently modeled as transparency
  EXPECT_FLOAT_EQ(0.1f, mat->Transparency());
}

/////////////////////////////////////////////////
// This test loads a box glb mesh with embedded compressed jpeg texture
TEST_F(MeshManager, LoadGlTF2BoxWithJPEGTexture)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "box_texture_jpg.glb");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());
  EXPECT_EQ(math::Vector3d(1, 1, 1), mesh->Max());
  EXPECT_EQ(math::Vector3d(-1, -1, -1), mesh->Min());

  EXPECT_EQ(24u, mesh->VertexCount());
  EXPECT_EQ(24u, mesh->NormalCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(24u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  // Make sure we can read the submesh name
  EXPECT_STREQ("Cube", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());

  // Make sure we read the material color values
  EXPECT_EQ(math::Color(0.4f, 0.4f, 0.4f, 1.0f), mat->Ambient());
  EXPECT_EQ(math::Color(1.0f, 1.0f, 1.0f, 1.0f), mat->Diffuse());
  EXPECT_EQ(math::Color(0.0f, 0.0f, 0.0f, 1.0f), mat->Specular());
  // Use the new globally unique canonical name format
  std::string expectedName = common::testing::TestFile("data",
      "box_texture_jpg.glb") + "#*0_Diffuse";
  EXPECT_EQ(expectedName, mat->TextureImage());
  EXPECT_NE(nullptr, mat->TextureData());
}

/////////////////////////////////////////////////
// Open a gltf mesh with an external texture
TEST_F(MeshManager, LoadGlTF2BoxExternalTexture)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "gltf", "PurpleCube.gltf");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());

  // Make sure we can read the submesh name
  EXPECT_STREQ("PurpleCube", mesh->SubMeshByIndex(0).lock()->Name().c_str());

  EXPECT_EQ(mesh->MaterialCount(), 1u);

  const common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_TRUE(mat.get());
  // External textures are not immediately loaded by AssimpLoader
  EXPECT_EQ(nullptr, mat->TextureData());
  auto testTextureFile =
    common::testing::TestFile("data/gltf", "PurpleCube_Diffuse.png");
  EXPECT_EQ(testTextureFile, mat->TextureImage());

  // Test that SpecularMap has data
  auto materialId = mesh->SubMeshByIndex(0).lock()->GetMaterialIndex();
  ASSERT_TRUE(materialId.has_value());
  auto material = mesh->MaterialByIndex(materialId.value());
  ASSERT_NE(material, nullptr);
  auto pbr = material->PbrMaterial();
  ASSERT_NE(pbr, nullptr);
  EXPECT_EQ(pbr->SpecularMap(), testTextureFile);
}

/////////////////////////////////////////////////
// Use a fully featured glb test asset, including PBR textures, emissive maps
// embedded textures, lightmaps, animations to test advanced glb features
TEST_F(MeshManager, LoadGlbPbrAsset)
{
  auto *mgr = common::MeshManager::Instance();
  std::string meshFilename =
    common::testing::TestFile("data", "fully_featured.glb");
  const common::Mesh *mesh = mgr->Load(meshFilename);

  EXPECT_EQ(meshFilename, mesh->Name());

  EXPECT_EQ(mesh->SubMeshCount(), 7u);
  EXPECT_STREQ("Floor", mesh->SubMeshByIndex(0).lock()->Name().c_str());
  EXPECT_STREQ("SquareShelf", mesh->SubMeshByIndex(1).lock()->Name().c_str());
  EXPECT_STREQ("OpenRoboticsLogo.002",
      mesh->SubMeshByIndex(2).lock()->Name().c_str());
  EXPECT_STREQ("OpenRoboticsLogo.001",
      mesh->SubMeshByIndex(3).lock()->Name().c_str());
  EXPECT_STREQ("EmissiveCube", mesh->SubMeshByIndex(4).lock()->Name().c_str());
  EXPECT_STREQ("OpenCola", mesh->SubMeshByIndex(5).lock()->Name().c_str());
  EXPECT_STREQ("OpenRoboticsLogo",
      mesh->SubMeshByIndex(6).lock()->Name().c_str());

  // Emissive cube has an embedded emissive texture
  auto materialId = mesh->SubMeshByIndex(4).lock()->GetMaterialIndex();
  ASSERT_TRUE(materialId.has_value());
  auto material = mesh->MaterialByIndex(materialId.value());
  ASSERT_NE(material, nullptr);
  auto pbr = material->PbrMaterial();
  ASSERT_NE(pbr, nullptr);
  EXPECT_NE(pbr->EmissiveMapData(), nullptr);

  // SquareShelf has full PBR textures, including metallicroughness
  // and ambient occlusion
  materialId = mesh->SubMeshByIndex(1).lock()->GetMaterialIndex();
  ASSERT_TRUE(materialId.has_value());
  material = mesh->MaterialByIndex(materialId.value());
  ASSERT_NE(material, nullptr);
  pbr = material->PbrMaterial();
  ASSERT_NE(pbr, nullptr);

  // Check the texture data itself
  auto img = material->TextureData();
  ASSERT_NE(img, nullptr);
  EXPECT_EQ(img->Width(), 512u);
  EXPECT_EQ(img->Height(), 512u);
  // A black and a white pixel
  EXPECT_EQ(img->Pixel(0, 0), math::Color(0.0f, 0.0f, 0.0f, 1.0f));
  EXPECT_EQ(img->Pixel(100, 100), math::Color(1.0f, 1.0f, 1.0f, 1.0f));

  EXPECT_NE(pbr->NormalMapData(), nullptr);
  // Metallic roughness and alpha from textures only works in assimp > 5.2.0
  // Alpha from textures
  EXPECT_TRUE(material->TextureAlphaEnabled());
  EXPECT_TRUE(material->TwoSidedEnabled());
  EXPECT_EQ(material->AlphaThreshold(), 0.5);
  // Metallic and roughness maps
  EXPECT_NE(pbr->MetalnessMapData(), nullptr);
  EXPECT_NE(pbr->RoughnessMapData(), nullptr);
  // Check pixel values to test metallicroughness texture splitting
  EXPECT_FLOAT_EQ(pbr->MetalnessMapData()->Pixel(256, 256).R(), 0.0f);
  EXPECT_FLOAT_EQ(pbr->RoughnessMapData()->Pixel(256, 256).R(),
                  124.0f / 255.0f);

  EXPECT_EQ(pbr->LightMapTexCoordSet(), 1u);
  EXPECT_NE(pbr->LightMapData(), nullptr);

  // Mesh has 3 animations
  auto skel = mesh->MeshSkeleton();
  ASSERT_NE(skel, nullptr);
  ASSERT_EQ(skel->AnimationCount(), 3u);
  EXPECT_STREQ("Action1", skel->Animation(0)->Name().c_str());
  EXPECT_STREQ("Action2", skel->Animation(1)->Name().c_str());
  EXPECT_STREQ("Action3", skel->Animation(2)->Name().c_str());
}

/////////////////////////////////////////////////
TEST_F(MeshManager, LoadGLTF2Triangle)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
        "multiple_texture_coordinates_triangle.glb"));
  ASSERT_TRUE(mesh);

  EXPECT_EQ(6u, mesh->VertexCount());
  EXPECT_EQ(6u, mesh->NormalCount());
  EXPECT_EQ(6u, mesh->IndexCount());
  EXPECT_EQ(6u, mesh->TexCoordCount());
  EXPECT_EQ(2u, mesh->SubMeshCount());
  EXPECT_EQ(1u, mesh->MaterialCount());

  auto sm = mesh->SubMeshByIndex(0u);
  auto subMesh = sm.lock();
  EXPECT_NE(nullptr, subMesh);
  EXPECT_EQ(math::Vector3d(0, 0, 0), subMesh->Vertex(0u));
  EXPECT_EQ(math::Vector3d(10, 0, 0), subMesh->Vertex(1u));
  EXPECT_EQ(math::Vector3d(10, 10, 0), subMesh->Vertex(2u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMesh->Normal(2u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(1u));
  EXPECT_EQ(math::Vector2d(0, 1), subMesh->TexCoord(2u));

  auto smb = mesh->SubMeshByIndex(1u);
  auto subMeshB = smb.lock();
  EXPECT_NE(nullptr, subMeshB);
  EXPECT_EQ(math::Vector3d(10, 0, 0), subMeshB->Vertex(0u));
  EXPECT_EQ(math::Vector3d(20, 0, 0), subMeshB->Vertex(1u));
  EXPECT_EQ(math::Vector3d(20, 10, 0), subMeshB->Vertex(2u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, 1), subMeshB->Normal(2u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(0u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(1u));
  EXPECT_EQ(math::Vector2d(0, 1), subMeshB->TexCoord(2u));
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadSTL)
{
  auto *mgr = common::MeshManager::Instance();
  auto mesh = mgr->Load("");
  EXPECT_EQ(nullptr, mesh);

  std::string cubeFilepath = common::testing::TestFile("data", "cube.stl");
  mesh = mgr->Load(cubeFilepath);
  EXPECT_NE(nullptr, mesh);

  EXPECT_EQ(cubeFilepath, mesh->Name().c_str());
  EXPECT_EQ(math::Vector3d(20, 0, 20), mesh->Max());
  EXPECT_EQ(math::Vector3d(0, -20, 0), mesh->Min());
  EXPECT_EQ(0u, mesh->MaterialCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(0u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());

  auto sm = mesh->SubMeshByIndex(0u);
  auto subMesh = sm.lock();
  EXPECT_NE(nullptr, subMesh);
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(2u));

  EXPECT_EQ(mesh->VertexCount(), mesh->NormalCount());
  std::vector<std::vector<double>> vertexValues {
    {20, 0, 0}, {0, -20, 0}, {0, 0, 0},
    {0, -20, 0}, {20, 0, 0}, {20, -20, 0},
    {20, -20, 20}, {0, -20, 0}, {20, -20, 0},
    {0, -20, 0}, {20, -20, 20}, {0, -20, 20},
    {20, 0, 0}, {20, -20, 20}, {20, -20, 0},
    {20, -20, 20}, {20, 0, 0}, {20, 0, 20},
    {20, -20, 20}, {0, 0, 20}, {0, -20, 20},
    {0, 0, 20}, {20, -20, 20}, {20, 0, 20},
    {0, 0, 20}, {0, -20, 0}, {0, -20, 20},
    {0, -20, 0}, {0, 0, 20}, {0, 0, 0},
    {0, 0, 20}, {20, 0, 0}, {0, 0, 0},
    {20, 0, 0}, {0, 0, 20}, {20, 0, 20}
  };

  EXPECT_EQ(vertexValues.size(), subMesh->IndexCount());
  for (unsigned int i = 0; i < subMesh->IndexCount(); ++i)
  {
    math::Vector3d vertexCoord(vertexValues[i][0],
                               vertexValues[i][1],
                               vertexValues[i][2]);
    EXPECT_EQ(subMesh->Vertex(subMesh->Index(i)), vertexCoord);
  }

  EXPECT_STREQ("model", mesh->SubMeshByIndex(0).lock()->Name().c_str());
  mgr->RemoveAll();

  std::string cubeBinFilepath = common::testing::TestFile(
                                    "data", "cube_binary.stl");
  mesh = mgr->Load(cubeBinFilepath);
  EXPECT_NE(nullptr, mesh);

  EXPECT_EQ(cubeBinFilepath, mesh->Name().c_str());
  EXPECT_EQ(math::Vector3d(20, 0, 20), mesh->Max());
  EXPECT_EQ(math::Vector3d(0, -20, 0), mesh->Min());
  EXPECT_EQ(0u, mesh->MaterialCount());
  EXPECT_EQ(36u, mesh->IndexCount());
  EXPECT_EQ(0u, mesh->TexCoordCount());
  EXPECT_EQ(1u, mesh->SubMeshCount());

  sm = mesh->SubMeshByIndex(0u);
  subMesh = sm.lock();
  EXPECT_NE(nullptr, subMesh);
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(0u));
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(1u));
  EXPECT_EQ(math::Vector3d(0, 0, -1), subMesh->Normal(2u));
  EXPECT_EQ(mesh->VertexCount(), mesh->NormalCount());
  // Coordinates of the vertices should be the same as in the cube.stl
  EXPECT_EQ(vertexValues.size(), subMesh->IndexCount());
  for (unsigned int i = 0; i < subMesh->IndexCount(); ++i)
  {
    math::Vector3d vertexCoord(
      vertexValues[i][0], vertexValues[i][1], vertexValues[i][2]);
    EXPECT_EQ(subMesh->Vertex(subMesh->Index(i)), vertexCoord);
  }

  EXPECT_STREQ("", mesh->SubMeshByIndex(0).lock()->Name().c_str());
}

/////////////////////////////////////////////////
// A <float_array> without a count attribute must not crash any loader.
// The malformed source is rejected and an empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionNoCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_no_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A non numeric count attribute must be caught, not throw. The
// malformed source is rejected and an empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionBadCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_bad_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A missing accessor stride attribute must not crash any loader. The
// source is rejected and an empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionNoStride)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_no_stride.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// An overflowing float value must be handled gracefully, not throw.
// The malformed source is rejected and an empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionOverflow)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_overflow.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A zero accessor stride must be rejected: it previously caused an
// infinite read loop in the COLLADA loader. An empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionZeroStride)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_zero_stride.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A negative float_array count must be rejected: it previously drove a
// huge (wrapped around) allocation. An empty mesh is returned.
TEST_P(MeshManagerLoad, LoadMalformedPositionNegativeCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data",
      "malformed_position_negative_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A normal source without a count attribute must not crash any loader.
// The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedNormalNoCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_normal_no_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A non numeric count attribute in a normal source must be caught, not
// throw. The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedNormalBadCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_normal_bad_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A missing accessor stride attribute in a normal source must not crash
// any loader. The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedNormalNoStride)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_normal_no_stride.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A texcoord source without a count attribute must not crash any loader.
// The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedTexcoordNoCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_texcoord_no_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A non numeric count attribute in a texcoord source must be caught, not
// throw. The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedTexcoordBadCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_texcoord_bad_count.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A missing accessor stride attribute in a texcoord source must not
// crash any loader. The submesh that references it is skipped.
TEST_P(MeshManagerLoad, LoadMalformedTexcoordNoStride)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_texcoord_no_stride.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A texcoord source whose accessor count times stride disagrees with
// the float_array count must not crash. The submesh is skipped.
TEST_P(MeshManagerLoad, LoadMalformedTexcoordMismatch)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_texcoord_mismatch.dae"));
  ASSERT_NE(nullptr, mesh);
  EXPECT_EQ(0u, mesh->SubMeshCount());
  EXPECT_EQ(0u, mesh->VertexCount());
  EXPECT_EQ(0u, mesh->IndexCount());
}

/////////////////////////////////////////////////
// A count far larger than the actual data must neither over allocate nor
// read out of bounds. Recovery policies differ: the COLLADA loader keeps
// the values that are present, assimp discards the geometry.
TEST_P(MeshManagerLoad, LoadMalformedPositionHugeCount)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_position_huge_count.dae"));
  ASSERT_NE(nullptr, mesh);
  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(0u, mesh->SubMeshCount());
    EXPECT_EQ(0u, mesh->VertexCount());
    EXPECT_EQ(0u, mesh->IndexCount());
  }
  else
  {
    EXPECT_EQ(1u, mesh->SubMeshCount());
    EXPECT_EQ(3u, mesh->VertexCount());
    EXPECT_EQ(3u, mesh->IndexCount());
  }
}

/////////////////////////////////////////////////
// An empty <init_from/> element is valid COLLADA and must not crash.
// The COLLADA loader keeps the geometry and creates the material with no
// texture assigned. The assimp outcome depends on how the library was
// built: with assertions enabled (e.g. the Ubuntu packages) the import
// fails and an empty mesh is returned, without assertions (e.g. Homebrew)
// the geometry is imported. Either way the process must not crash.
TEST_P(MeshManagerLoad, LoadEmptyInitFrom)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "empty_init_from.dae"));
  ASSERT_NE(nullptr, mesh);
  if (this->forceAssimpEnv)
  {
    EXPECT_TRUE(mesh->VertexCount() == 0u || mesh->VertexCount() == 3u)
        << "unexpected vertex count " << mesh->VertexCount();
  }
  else
  {
    EXPECT_EQ(3u, mesh->VertexCount());
    ASSERT_EQ(1u, mesh->MaterialCount());
    common::MaterialPtr mat = mesh->MaterialByIndex(0u);
    ASSERT_NE(nullptr, mat);
    EXPECT_TRUE(mat->TextureImage().empty());
  }
}

/////////////////////////////////////////////////
// A negative index in <p> must be rejected: strtoul would silently wrap
// it to a huge unsigned value that reads out of bounds. Recovery policies
// differ: the COLLADA loader keeps the indices parsed before the invalid
// one, assimp rejects the geometry.
TEST_P(MeshManagerLoad, LoadMalformedPNegativeIndex)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_p_negative_index.dae"));
  ASSERT_NE(nullptr, mesh);
  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(0u, mesh->SubMeshCount());
    EXPECT_EQ(0u, mesh->VertexCount());
    EXPECT_EQ(0u, mesh->IndexCount());
  }
  else
  {
    EXPECT_EQ(1u, mesh->SubMeshCount());
    EXPECT_EQ(1u, mesh->VertexCount());
    EXPECT_EQ(1u, mesh->IndexCount());
  }
}

/////////////////////////////////////////////////
// A polylist whose <p> holds fewer indices than <vcount> declares must be
// truncated, not read out of bounds. Recovery policies differ: the
// COLLADA loader keeps the complete first triangle, assimp rejects the
// geometry.
TEST_P(MeshManagerLoad, LoadMalformedPolylistShortP)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "malformed_polylist_short_p.dae"));
  ASSERT_NE(nullptr, mesh);
  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(0u, mesh->SubMeshCount());
    EXPECT_EQ(0u, mesh->VertexCount());
    EXPECT_EQ(0u, mesh->IndexCount());
  }
  else
  {
    EXPECT_EQ(1u, mesh->SubMeshCount());
    EXPECT_EQ(3u, mesh->VertexCount());
    EXPECT_EQ(3u, mesh->IndexCount());
  }
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadLines)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "xy_square_lines.dae"));
  ASSERT_TRUE(mesh);
  auto subMesh = mesh->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, subMesh);
  EXPECT_EQ(1u, mesh->SubMeshCount());
  EXPECT_EQ(common::SubMesh::LINES, subMesh->SubMeshPrimitiveType());
  EXPECT_EQ(8u, mesh->IndexCount());

  if (this->forceAssimpEnv)
  {
    EXPECT_EQ(4u, mesh->VertexCount());
  }
  else
  {
    // 4 line segments, each contributes 2 vertices and 2 indices.
    EXPECT_EQ(8u, mesh->VertexCount());
  }
}

/////////////////////////////////////////////////
TEST_P(MeshManagerLoad, LoadTextureMaterial)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "xy_triangle_texture.dae"));
  ASSERT_TRUE(mesh);

  EXPECT_EQ(3u, mesh->VertexCount());
  EXPECT_EQ(3u, mesh->TexCoordCount());
  ASSERT_EQ(1u, mesh->MaterialCount());

  common::MaterialPtr mat = mesh->MaterialByIndex(0u);
  ASSERT_NE(nullptr, mat);

  // The diffuse texture chain should have been resolved and stored.
  EXPECT_FALSE(mat->TextureImage().empty());
  EXPECT_NE(mat->TextureImage().find("xy_triangle_texture.png"),
      std::string::npos);
}

/////////////////////////////////////////////////
// A file whose root element is not <COLLADA> must return null, not crash.
TEST_P(MeshManagerLoad, LoadNoColladaTag)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "no_collada_tag.dae"));
  if (this->forceAssimpEnv)
  {
    ASSERT_NE(nullptr, mesh);
    EXPECT_EQ(0u, mesh->SubMeshCount());
    EXPECT_EQ(0u, mesh->VertexCount());
    EXPECT_EQ(0u, mesh->IndexCount());
  }
  else
  {
    EXPECT_EQ(nullptr, mesh);
#ifndef _WIN32
    common::Console::Root().RawLogger().flush();
    EXPECT_NE(LogContent().find("Missing COLLADA tag"), std::string::npos);
#endif
  }
}

/////////////////////////////////////////////////
// An unsupported version is reported for ColladaLoader but the mesh still loads
TEST_P(MeshManagerLoad, LoadBadVersion)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "bad_version.dae"));
  ASSERT_TRUE(mesh);
  EXPECT_EQ(3u, mesh->VertexCount());
  if (!this->forceAssimpEnv)
  {
#ifndef _WIN32
    common::Console::Root().RawLogger().flush();
    EXPECT_NE(LogContent().find("Invalid collada file"), std::string::npos);
#endif
  }
}

/////////////////////////////////////////////////
// A <scene> referencing a missing visual_scene must not crash.
TEST_P(MeshManagerLoad, LoadMissingVisualScene)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "missing_visual_scene.dae"));
  ASSERT_TRUE(mesh);
  EXPECT_EQ(0u, mesh->VertexCount());
  if (!this->forceAssimpEnv)
  {
#ifndef _WIN32
    common::Console::Root().RawLogger().flush();
    EXPECT_NE(LogContent().find("Unable to find visual_scene"),
        std::string::npos);
#endif
  }
}

namespace
{
/// \brief Assert the expected positions, normals, and optional UVs produced
/// by the shared-offset and offset-gap COLLADA test fixtures.
void VerifySharedOffsetMesh(const common::Mesh *_mesh, bool _expectTexCoords)
{
  ASSERT_NE(nullptr, _mesh);
  ASSERT_EQ(1u, _mesh->SubMeshCount());
  EXPECT_EQ(6u, _mesh->IndexCount());
  EXPECT_GT(_mesh->VertexCount(), 0u);
  EXPECT_EQ(_mesh->VertexCount(), _mesh->NormalCount());
  if (_expectTexCoords)
  {
    EXPECT_EQ(_mesh->VertexCount(), _mesh->TexCoordCount());
  }

  auto subMesh = _mesh->SubMeshByIndex(0u).lock();
  ASSERT_NE(nullptr, subMesh);
  EXPECT_EQ(gz::math::Vector3d(0, 0, 0), subMesh->Min());
  EXPECT_EQ(gz::math::Vector3d(1, 1, 1), subMesh->Max());

  bool foundYVertex = false;
  bool foundZVertex = false;
  for (unsigned int i = 0; i < subMesh->VertexCount(); ++i)
  {
    const auto &v = subMesh->Vertex(i);
    if (v == gz::math::Vector3d(0, 1, 0))
    {
      EXPECT_EQ(gz::math::Vector3d(0, 0, 1), subMesh->Normal(i));
      if (_expectTexCoords)
      {
        EXPECT_EQ(gz::math::Vector2d(0, 0), subMesh->TexCoord(i));
      }
      foundYVertex = true;
    }
    else if (v == gz::math::Vector3d(0, 0, 1))
    {
      EXPECT_EQ(gz::math::Vector3d(0, 1, 0), subMesh->Normal(i));
      if (_expectTexCoords)
      {
        EXPECT_EQ(gz::math::Vector2d(1, 0), subMesh->TexCoord(i));
      }
      foundZVertex = true;
    }
  }
  EXPECT_TRUE(foundYVertex);
  EXPECT_TRUE(foundZVertex);
}

/// \brief Write a minimal COLLADA 1.4.1 file wrapping a primitive element.
std::string WriteTempCollada(const std::string &_dir,
    const std::string &_filename, const std::string &_primitiveXml)
{
  const std::string path = common::joinPaths(_dir, _filename);
  std::ofstream out(path);
  out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
      << "<COLLADA xmlns=\"http://www.collada.org/2005/11/COLLADASchema\""
      << " version=\"1.4.1\">\n"
      << "  <asset><up_axis>Z_UP</up_axis></asset>\n"
      << "  <library_geometries>\n"
      << "    <geometry id=\"meshId0\" name=\"meshId0\">\n"
      << "      <mesh>\n"
      << "        <source id=\"meshId0-positions\">\n"
      << "          <float_array id=\"meshId0-positions-array\""
      << " count=\"18\">0 0 0 1 0 0 0 1 0 0 0 0 0 0 1 1 0 0"
      << "</float_array>\n"
      << "          <technique_common>\n"
      << "            <accessor source=\"#meshId0-positions-array\""
      << " count=\"6\" stride=\"3\">\n"
      << "              <param name=\"X\" type=\"float\"/>\n"
      << "              <param name=\"Y\" type=\"float\"/>\n"
      << "              <param name=\"Z\" type=\"float\"/>\n"
      << "            </accessor>\n"
      << "          </technique_common>\n"
      << "        </source>\n"
      << "        <source id=\"meshId0-normals\">\n"
      << "          <float_array id=\"meshId0-normals-array\""
      << " count=\"18\">0 0 1 0 0 1 0 0 1 0 1 0 0 1 0 0 1 0"
      << "</float_array>\n"
      << "          <technique_common>\n"
      << "            <accessor source=\"#meshId0-normals-array\""
      << " count=\"6\" stride=\"3\">\n"
      << "              <param name=\"X\" type=\"float\"/>\n"
      << "              <param name=\"Y\" type=\"float\"/>\n"
      << "              <param name=\"Z\" type=\"float\"/>\n"
      << "            </accessor>\n"
      << "          </technique_common>\n"
      << "        </source>\n"
      << "        <vertices id=\"meshId0-vertices\">\n"
      << "          <input semantic=\"POSITION\""
      << " source=\"#meshId0-positions\"/>\n"
      << "        </vertices>\n"
      << "        " << _primitiveXml << "\n"
      << "      </mesh>\n"
      << "    </geometry>\n"
      << "  </library_geometries>\n"
      << "  <library_visual_scenes>\n"
      << "    <visual_scene id=\"Scene\" name=\"Scene\">\n"
      << "      <node id=\"meshId0-node\" name=\"meshId0-node\""
      << " type=\"NODE\">\n"
      << "        <instance_geometry url=\"#meshId0\"/>\n"
      << "      </node>\n"
      << "    </visual_scene>\n"
      << "  </library_visual_scenes>\n"
      << "  <scene><instance_visual_scene url=\"#Scene\"/></scene>\n"
      << "</COLLADA>\n";
  out.close();
  return path;
}
}  // namespace

/////////////////////////////////////////////////
// Multiple <input> elements sharing the same offset (e.g. VERTEX and NORMAL
// both at offset="0", as exported by Assimp 4+) must be read with the unique
// offset stride rather than the sum of input counts.
TEST_P(MeshManagerLoad, LoadSharedOffsetPolylist)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "shared_offset_polylist.dae"));
  VerifySharedOffsetMesh(mesh, false);
}

/////////////////////////////////////////////////
// Multiple <input> elements sharing offset="0" combined with a separate
// TEXCOORD input at offset="1" in a <triangles> primitive.
TEST_P(MeshManagerLoad, LoadSharedOffsetTriangles)
{
  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(
      common::testing::TestFile("data", "shared_offset_triangles.dae"));
  VerifySharedOffsetMesh(mesh, true);
}

/////////////////////////////////////////////////
// <input> offsets with a gap (VERTEX at offset="0" and NORMAL at offset="2")
// must use stride max_offset + 1 = 3 and skip the unused slot at offset 1.
TEST_P(MeshManagerLoad, LoadOffsetGapPolylist)
{
  auto tempDir = common::testing::MakeTestTempDirectory();
  ASSERT_NE(nullptr, tempDir);
  ASSERT_TRUE(tempDir->Valid());

  const std::string daePath = WriteTempCollada(tempDir->Path(),
      "offset_gap_polylist.dae",
      "<polylist count=\"2\">"
      "<input offset=\" 0 \" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<input offset=\"\t2\n\" semantic=\"NORMAL\""
      " source=\"#meshId0-normals\"/>"
      "<vcount>3 3</vcount>"
      "<p>0 99 0 1 99 1 2 99 2 3 99 3 4 99 4 5 99 5</p>"
      "</polylist>");

  auto *mgr = common::MeshManager::Instance();
  const common::Mesh *mesh = mgr->Load(daePath);
  VerifySharedOffsetMesh(mesh, false);
}

/////////////////////////////////////////////////
// Malformed <input> offset attributes, missing <input> elements, and strides
// larger than <p> must be rejected cleanly with an error log.
TEST_F(MeshManager, ColladaInvalidInputOffsetsAndStride)
{
  auto tempDir = common::testing::MakeTestTempDirectory();
  ASSERT_NE(nullptr, tempDir);
  ASSERT_TRUE(tempDir->Valid());

  struct ErrorCase
  {
    const char *filename;
    const char *primitiveXml;
    const char *expectedLog;
  };

  const ErrorCase kCases[] = {
    {
      "missing_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has missing offset attribute"
    },
    {
      "missing_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has missing offset attribute"
    },
    {
      "neg_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"-1\" semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has invalid offset attribute[-1]"
    },
    {
      "neg_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"-1\" semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has invalid offset attribute[-1]"
    },
    {
      "alpha_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"abc\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has invalid offset attribute[abc]"
    },
    {
      "trailing_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"1abc\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has invalid offset attribute[1abc]"
    },
    {
      "float_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"1.7\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has invalid offset attribute[1.7]"
    },
    {
      "overflow_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"99999999999\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has invalid offset attribute[99999999999]"
    },
    {
      "uintmax_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"4294967295\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has invalid offset attribute[4294967295]"
    },
    {
      "hex_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"0x1\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has invalid offset attribute[0x1]"
    },
    {
      "plus_offset_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"+1\" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input has invalid offset attribute[+1]"
    },
    {
      "blank_offset_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"   \" semantic=\"VERTEX\""
      " source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input has invalid offset attribute[   ]"
    },
    {
      "no_inputs_polylist.dae",
      "<polylist count=\"1\"><vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist has no valid input offsets"
    },
    {
      "no_inputs_triangles.dae",
      "<triangles count=\"1\"><p>0 1 2</p></triangles>",
      "Triangles has no valid input offsets"
    },
    {
      "stride_too_large_polylist.dae",
      "<polylist count=\"1\">"
      "<input offset=\"10\" semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<vcount>3</vcount><p>0 1 2</p></polylist>",
      "Polylist input stride[11] exceeds <p> index count[3]"
    },
    {
      "stride_too_large_triangles.dae",
      "<triangles count=\"1\">"
      "<input offset=\"10\" semantic=\"VERTEX\" source=\"#meshId0-vertices\"/>"
      "<p>0 1 2</p></triangles>",
      "Triangles input stride[11] exceeds <p> index count[3]"
    },
  };

  common::ColladaLoader loader;
  for (const auto &tc : kCases)
  {
    const std::string daePath = WriteTempCollada(
        tempDir->Path(), tc.filename, tc.primitiveXml);
    std::unique_ptr<common::Mesh> mesh(loader.Load(daePath));
    ASSERT_NE(nullptr, mesh) << tc.filename;
    EXPECT_EQ(0u, mesh->SubMeshCount()) << tc.filename;
    EXPECT_EQ(0u, mesh->VertexCount()) << tc.filename;
    EXPECT_EQ(0u, mesh->IndexCount()) << tc.filename;
#ifndef _WIN32
    common::Console::Root().RawLogger().flush();
    const std::string expected = std::string(tc.expectedLog) +
        " in Collada file[" + daePath + "]";
    EXPECT_NE(this->LogContent().find(expected), std::string::npos)
        << tc.filename << " expected log substring: " << expected;
#endif
  }
}
