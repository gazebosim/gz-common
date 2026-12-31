/*
 * Copyright (C) 2026 Open Source Robotics Foundation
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

#include <gz/math/Matrix4.hh>
#include <gz/math/Vector3.hh>

#include "gz/common/NodeTransform.hh"

#include "gz/common/testing/AutoLogFixture.hh"

using namespace gz;
class NodeTransformTest : public common::testing::AutoLogFixture { };

/////////////////////////////////////////////////
TEST_F(NodeTransformTest, SetComponent)
{
  common::NodeTransform nt(common::TRANSLATE);
  nt.SetSourceValues(math::Vector3d(1, 2, 3));

  nt.SetComponent(0, 5.0);
  nt.RecalculateMatrix();
  EXPECT_EQ(math::Vector3d(5, 2, 3), nt.Get().Translation());
}

/////////////////////////////////////////////////
// An index past the end of the source values must be ignored instead of
// writing out of bounds.
TEST_F(NodeTransformTest, SetComponentOutOfRange)
{
  common::NodeTransform nt(common::TRANSLATE);
  nt.SetSourceValues(math::Vector3d(1, 2, 3));

  nt.SetComponent(3, 9.0);
  nt.SetComponent(45, 9.0);
  nt.RecalculateMatrix();
  EXPECT_EQ(math::Vector3d(1, 2, 3), nt.Get().Translation());

  // No source values have been set yet
  common::NodeTransform empty;
  empty.SetComponent(0, 9.0);
  EXPECT_EQ(math::Matrix4d::Identity, empty.Get());
}
