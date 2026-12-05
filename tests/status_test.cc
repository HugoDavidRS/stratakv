#include "stratakv/status.h"

#include <gtest/gtest.h>

namespace stratakv {
namespace {

TEST(Status, PorDefectoEsExito) {
  const Status s;
  EXPECT_TRUE(s.ok());
  EXPECT_EQ(s.ToString(), "OK");
  EXPECT_EQ(Status::Ok().code(), Status::Code::kOk);
}

TEST(Status, CadaCodigoTieneSuNombreYMensaje) {
  EXPECT_EQ(Status::NotFound().ToString(), "NotFound");
  EXPECT_EQ(Status::NotFound("k").ToString(), "NotFound: k");
  EXPECT_EQ(Status::Corruption("crc").ToString(), "Corruption: crc");
  EXPECT_EQ(Status::IOError("disco").ToString(), "IOError: disco");
  EXPECT_EQ(Status::InvalidArgument("x").ToString(), "InvalidArgument: x");
  EXPECT_EQ(Status::Busy("y").ToString(), "Busy: y");

  EXPECT_TRUE(Status::NotFound().IsNotFound());
  EXPECT_TRUE(Status::Corruption("").IsCorruption());
  EXPECT_TRUE(Status::IOError("").IsIOError());
  EXPECT_TRUE(Status::InvalidArgument("").IsInvalidArgument());
  EXPECT_TRUE(Status::Busy("").IsBusy());
  EXPECT_FALSE(Status::Busy("").ok());
  EXPECT_EQ(Status::IOError("m").message(), "m");
}

}  // namespace
}  // namespace stratakv
